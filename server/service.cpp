#include "service.hpp"
#include "core/ipc/archive.hpp"
#include <cstdlib>
// Ubuntu 24.04 ships pqxx 7.8 built with C++17. Its headers otherwise
// select a different exception ABI when consumed by a C++20 application.
#ifdef LDM_PQXX_CXX17_ABI
#include <version>
#pragma push_macro("__cpp_lib_source_location")
#undef __cpp_lib_source_location
#endif
#include <pqxx/pqxx>
#ifdef LDM_PQXX_CXX17_ABI
#pragma pop_macro("__cpp_lib_source_location")
#endif
#include <regex>
#include <sodium.h>
using ldm::Json;
static std::string required(const Json &j, const char *key, std::size_t max = 256) {
    auto s = j.at(key).get<std::string>();
    if (s.empty() || s.size() > max)
        throw std::runtime_error(std::string("Invalid ") + key);
    return s;
}
static std::string randomToken() {
    unsigned char b[32];
    randombytes_buf(b, sizeof b);
    char out[65];
    sodium_bin2hex(out, sizeof out, b, sizeof b);
    return out;
}
Json dispatch(const Json &r, const std::string &) {
    pqxx::connection db(std::getenv("DATABASE_URL")
                            ? std::getenv("DATABASE_URL")
                            : "dbname=locations user=locations password=locations host=localhost");
    pqxx::work tx(db);
    auto op = required(r, "op");
    Json p = r.value("data", Json::object()), out = Json::object();
    if (op == "register") {
        auto username = required(p, "username", 32), password = required(p, "password", 128);
        if (!std::regex_match(username, std::regex("[a-zA-Z0-9_]{3,32}")) || password.size() < 10)
            throw std::runtime_error(
                "Username: 3-32 letters/digits/underscore; password: 10-128 bytes");
        char hash[crypto_pwhash_STRBYTES];
        if (crypto_pwhash_str(hash, password.data(), password.size(),
                              crypto_pwhash_OPSLIMIT_INTERACTIVE,
                              crypto_pwhash_MEMLIMIT_INTERACTIVE))
            throw std::runtime_error("Password hashing failed");
        auto rows = tx.exec_params("INSERT INTO users(username,password,display_name) "
                                   "VALUES($1,$2,$3) ON CONFLICT DO NOTHING RETURNING id",
                                   username, hash, p.value("display_name", username));
        if (rows.empty())
            throw std::runtime_error("Username already exists");
    } else if (op == "login") {
        auto rows = tx.exec_params("SELECT id,password,display_name FROM users WHERE username=$1",
                                   required(p, "username", 32));
        auto password = required(p, "password", 128);
        if (rows.empty() ||
            crypto_pwhash_str_verify(rows[0]["password"].c_str(), password.data(), password.size()))
            throw std::runtime_error("Invalid credentials");
        auto token = randomToken();
        auto uid = rows[0]["id"].as<long long>();
        tx.exec_params("INSERT INTO sessions(token,user_id) VALUES($1,$2)", token, uid);
        auto count =
            tx.exec_params("SELECT count(*) FROM shares WHERE recipient=$1 AND status='pending'",
                           uid)[0][0]
                .as<int>();
        out = {{"token", token},
               {"user_id", uid},
               {"display_name", rows[0]["display_name"].as<std::string>()},
               {"pending_shares", count}};
    } else {
        auto session =
            tx.exec_params("SELECT user_id FROM sessions WHERE token=$1 AND expires_at>now()",
                           required(r, "token", 64));
        if (session.empty())
            throw std::runtime_error("Session expired; please log in");
        auto uid = session[0][0].as<long long>();
        // All mutations of one account use the same transaction-scoped lock.
        tx.exec_params("SELECT pg_advisory_xact_lock($1)", uid);
        if (op == "logout")
            tx.exec_params("DELETE FROM sessions WHERE token=$1", r["token"].get<std::string>());
        else if (op == "profile") {
            if (p.contains("display_name"))
                tx.exec_params("UPDATE users SET display_name=$1 WHERE id=$2",
                               required(p, "display_name", 100), uid);
            auto row =
                tx.exec_params("SELECT username,display_name FROM users WHERE id=$1", uid)[0];
            out = {{"username", row[0].as<std::string>()},
                   {"display_name", row[1].as<std::string>()}};
        } else if (op == "users.search") {
            out = Json::array();
            auto q = required(p, "query", 32);
            for (auto row : tx.exec_params("SELECT username,display_name FROM users WHERE username "
                                           "ILIKE $1 AND id<>$2 ORDER BY username LIMIT 20",
                                           q + "%", uid))
                out.push_back({{"username", row[0].as<std::string>()},
                               {"display_name", row[1].as<std::string>()}});
        } else if (op == "sync") {
            auto changes = p.value("changes", Json::array());
            if (!changes.is_array() || changes.size() > 500)
                throw std::runtime_error("Maximum 500 changes per sync");
            out = {{"conflicts", Json::array()}, {"places", Json::array()}};
            for (auto item : changes) {
                auto id = required(item, "id", 64);
                auto base = item.value("revision", 0LL);
                auto current = tx.exec_params(
                    "SELECT revision,data FROM places WHERE user_id=$1 AND id=$2 FOR UPDATE", uid,
                    id);
                if ((current.empty() && base != 0) ||
                    (!current.empty() && current[0][0].as<long long>() != base)) {
                    out["conflicts"].push_back(id);
                    continue;
                }
                // Provenance can only be assigned by accepting a share.
                item.erase("shared_by");
                if (!current.empty()) {
                    auto old = Json::parse(current[0][1].as<std::string>());
                    if (old.contains("shared_by"))
                        item["shared_by"] = old["shared_by"];
                }
                required(item, "name", 200);
                required(item, "category", 80);
                item["revision"] = base + 1;
                tx.exec_params(
                    "INSERT INTO places(user_id,id,data,revision,deleted) "
                    "VALUES($1,$2,$3::jsonb,$4,$5) ON CONFLICT(user_id,id) DO UPDATE SET "
                    "data=EXCLUDED.data,revision=EXCLUDED.revision,deleted=EXCLUDED.deleted",
                    uid, id, item.dump(), base + 1, item.value("deleted", false));
            }
            for (auto row :
                 tx.exec_params("SELECT data FROM places WHERE user_id=$1 ORDER BY id", uid))
                out["places"].push_back(Json::parse(row[0].as<std::string>()));
        } else if (op == "share") {
            auto place =
                tx.exec_params("SELECT data FROM places WHERE user_id=$1 AND id=$2 AND NOT deleted",
                               uid, required(p, "place_id", 64));
            auto recipient = tx.exec_params("SELECT id FROM users WHERE username=$1 AND id<>$2",
                                            required(p, "username", 32), uid);
            if (place.empty() || recipient.empty())
                throw std::runtime_error("Place or recipient not found");
            tx.exec_params("INSERT INTO shares(sender,recipient,place) VALUES($1,$2,$3::jsonb)",
                           uid, recipient[0][0].as<long long>(), place[0][0].as<std::string>());
        } else if (op == "notifications") {
            out = Json::array();
            for (auto row :
                 tx.exec_params("SELECT s.id,u.username,s.place,s.created_at::text FROM shares s "
                                "JOIN users u ON u.id=s.sender WHERE s.recipient=$1 AND "
                                "s.status='pending' ORDER BY s.id DESC",
                                uid))
                out.push_back({{"id", row[0].as<long long>()},
                               {"sender", row[1].as<std::string>()},
                               {"place", Json::parse(row[2].as<std::string>())},
                               {"created_at", row[3].as<std::string>()}});
        } else if (op == "share.respond") {
            auto rows = tx.exec_params(
                "SELECT s.place,u.username FROM shares s JOIN users u ON u.id=s.sender WHERE "
                "s.id=$1 AND s.recipient=$2 AND s.status='pending' FOR UPDATE OF s",
                p.at("id").get<long long>(), uid);
            if (rows.empty())
                throw std::runtime_error("Share not found or already handled");
            bool accept = p.at("accept").get<bool>();
            if (accept) {
                auto place = Json::parse(rows[0][0].as<std::string>());
                auto id = randomToken();
                place["id"] = id;
                place["revision"] = 1;
                place["deleted"] = false;
                place["shared_by"] = rows[0][1].as<std::string>();
                tx.exec_params("INSERT INTO places(user_id,id,data) VALUES($1,$2,$3::jsonb)", uid,
                               id, place.dump());
            }
            tx.exec_params("UPDATE shares SET status=$1 WHERE id=$2",
                           accept ? "accepted" : "rejected", p.at("id").get<long long>());
        } else if (op == "backup.create") {
            auto data = Json::array();
            for (auto row :
                 tx.exec_params("SELECT data FROM places WHERE user_id=$1 AND NOT deleted", uid))
                data.push_back(Json::parse(row[0].as<std::string>()));
            data = archiveViaWorker(data);
            auto row = tx.exec_params(
                "INSERT INTO backups(user_id,data) VALUES($1,$2::jsonb) RETURNING id", uid,
                data.dump())[0];
            out["id"] = row[0].as<long long>();
        } else if (op == "backup.list") {
            out = Json::array();
            for (auto row :
                 tx.exec_params("SELECT id,created_at::text,jsonb_array_length(data) FROM backups "
                                "WHERE user_id=$1 ORDER BY id DESC LIMIT 100",
                                uid))
                out.push_back({{"id", row[0].as<long long>()},
                               {"created_at", row[1].as<std::string>()},
                               {"count", row[2].as<int>()}});
        } else if (op == "backup.restore") {
            // Serialize restores with other restores; revision checks protect concurrent edits.
            tx.exec_params("SELECT pg_advisory_xact_lock($1)", uid);
            auto rows = tx.exec_params("SELECT data FROM backups WHERE user_id=$1 AND id=$2", uid,
                                       p.at("id").get<long long>());
            if (rows.empty())
                throw std::runtime_error("Backup not found");
            tx.exec_params("UPDATE places SET "
                           "deleted=true,revision=revision+1,data=jsonb_set(jsonb_set(data,'{"
                           "deleted}','true'),'{revision}',to_jsonb(revision+1)) WHERE user_id=$1",
                           uid);
            for (auto place : Json::parse(rows[0][0].as<std::string>())) {
                auto old = tx.exec_params("SELECT revision FROM places WHERE user_id=$1 AND id=$2",
                                          uid, place["id"].get<std::string>());
                long long rev = old.empty() ? 1 : old[0][0].as<long long>() + 1;
                place["revision"] = rev;
                place["deleted"] = false;
                tx.exec_params("INSERT INTO places(user_id,id,data,revision) "
                               "VALUES($1,$2,$3::jsonb,$4) ON CONFLICT(user_id,id) DO UPDATE SET "
                               "data=EXCLUDED.data,revision=EXCLUDED.revision,deleted=false",
                               uid, place["id"].get<std::string>(), place.dump(), rev);
            }
        } else
            throw std::runtime_error("Unknown operation");
    }
    tx.commit();
    return out;
}
