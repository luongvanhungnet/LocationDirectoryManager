#include "common.h"

static int readInput(const char *prompt, char *value, size_t size) {
    printf("%s", prompt);
    fflush(stdout);

    if (!fgets(value, size, stdin))
        return -1;

    size_t length = strcspn(value, "\n");
    if (value[length] != '\n') {
        int c;
        while ((c = getchar()) != '\n' && c != EOF) {}
        puts("Dữ liệu quá dài.");
        return 0;
    }

    value[length] = '\0';
    for (size_t i = 0; i < length; i++) {
        if (iscntrl((unsigned char)value[i])) {
            puts("Dữ liệu chứa ký tự điều khiển.");
            return 0;
        }
    }
    return 1;
}

static int exchange(int fd, char *request, int *loggedIn) {
    if (transferFrame(fd, request, 1) < 0)
        return -1;

    char reply[SIZE];
    while (transferFrame(fd, reply, 0) == 0) {
        if (reply[0] == 'E')
            return 0;
        if (reply[0] == 'L')
            *loggedIn = 1;
        if (reply[0] == 'O')
            *loggedIn = 0;
        puts(reply + 1);
    }
    return -1;
}

int main(int argc, char *argv[]) {
    int port = argc == 3 ? parsePort(argv[2]) : 0;
    if (!port) {
        fprintf(stderr, "Cách dùng: ./client IP_Addr Port_Number\n");
        return 1;
    }

    struct sockaddr_in address = {0};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    if (inet_pton(AF_INET, argv[1], &address.sin_addr) != 1) {
        fprintf(stderr, "Địa chỉ IPv4 không hợp lệ.\n");
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return 1;
    }
    if (connect(fd, (struct sockaddr *)&address, sizeof(address)) < 0 ||
        setNonBlocking(fd) < 0) {
        perror("connect/fcntl");
        close(fd);
        return 1;
    }

    int loggedIn = 0;
    int result = 0;
    while (1) {
        if (loggedIn) {
            puts("\n1. Xem danh mục\n2. Thêm địa điểm\n3. Xóa địa điểm");
            puts("4. Sao lưu danh mục\n5. Phục hồi danh mục\n6. Chia sẻ địa điểm");
            puts("7. Xem địa điểm được chia sẻ\n8. Lưu địa điểm được chia sẻ\n9. Đăng xuất");
        } else {
            puts("\n1. Đăng ký\n2. Đăng nhập");
        }
        puts("0. Thoát");

        char choice[16], a[FIELD_SIZE], b[FIELD_SIZE], c[FIELD_SIZE];
        int input = readInput("Chọn: ", choice, sizeof(choice));
        if (input < 0 || (input > 0 && strcmp(choice, "0") == 0))
            break;
        if (!input)
            continue;

        const char *command = NULL;
        const char *prompts[3] = {NULL};
        if (!loggedIn && (strcmp(choice, "1") == 0 || strcmp(choice, "2") == 0)) {
            command = choice[0] == '1' ? "REGISTER" : "LOGIN";
            prompts[0] = "Tên tài khoản: ";
            prompts[1] = "Mật khẩu: ";
        } else if (loggedIn && strlen(choice) == 1) {
            switch (choice[0]) {
                case '1': command = "LIST"; break;
                case '2':
                    command = "ADD";
                    prompts[0] = "Tên địa điểm: ";
                    prompts[1] = "Danh mục (Ăn uống, Cà phê, Rạp phim, Thời trang...): ";
                    prompts[2] = "Địa chỉ: ";
                    break;
                case '3': command = "DELETE"; prompts[0] = "Mã địa điểm: "; break;
                case '4': command = "BACKUP"; break;
                case '5':
                    command = "RESTORE";
                    input = readInput("Phục hồi sẽ thay thế danh mục hiện tại. Tiếp tục (y/n)? ",
                                      a, sizeof(a));
                    if (input < 0)
                        goto done;
                    if (!input || strcmp(a, "y") != 0)
                        continue;
                    break;
                case '6':
                    command = "SHARE";
                    prompts[0] = "Mã địa điểm: ";
                    prompts[1] = "Tên tài khoản bạn bè (có thể nhập @tên): ";
                    break;
                case '7': command = "INBOX"; break;
                case '8': command = "SAVE"; prompts[0] = "Mã chia sẻ: "; break;
                case '9': command = "LOGOUT"; break;
            }
        }

        if (!command) {
            puts("Lựa chọn không hợp lệ.");
            continue;
        }

        char request[SIZE] = {0};
        size_t length = (size_t)snprintf(request, sizeof(request), "%s", command);
        char *fields[] = {a, b, c};
        for (int i = 0; i < 3 && prompts[i]; i++) {
            input = readInput(prompts[i], fields[i], FIELD_SIZE);
            if (input <= 0)
                break;
            length += (size_t)snprintf(request + length, sizeof(request) - length,
                                       "\t%s", fields[i]);
        }
        if (input < 0)
            break;
        if (!input)
            continue;

        if (exchange(fd, request, &loggedIn) < 0) {
            fprintf(stderr, "Mất kết nối với server.\n");
            result = 1;
            break;
        }
    }

done:
    close(fd);
    return result;
}
