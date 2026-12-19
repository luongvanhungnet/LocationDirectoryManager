#define _XOPEN_SOURCE 700
#include "common.h"
#include <locale.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <wchar.h>

typedef struct {
    const char *title;
    const char *command;
    const char *fields[3];
    const char *confirmation;
} Action;

static const Action accountActions[] = {
    {"Đăng ký", "REGISTER", {"Tên tài khoản", "Mật khẩu"}, NULL},
    {"Đăng nhập", "LOGIN", {"Tên tài khoản", "Mật khẩu"}, NULL},
};

static const Action directoryActions[] = {
    {"Xem danh mục", "LIST", {NULL}, NULL},
    {"Thêm địa điểm", "ADD", {"Tên địa điểm", "Danh mục", "Địa chỉ"}, NULL},
    {"Xóa địa điểm", "DELETE", {"Mã địa điểm"}, NULL},
    {"Sao lưu danh mục", "BACKUP", {NULL}, NULL},
    {"Phục hồi danh mục", "RESTORE", {NULL}, "Phục hồi sẽ thay thế danh mục hiện tại."},
    {"Chia sẻ địa điểm", "SHARE", {"Mã địa điểm", "Tài khoản bạn bè (có thể nhập @tên)"}, NULL},
    {"Xem địa điểm được chia sẻ", "INBOX", {NULL}, NULL},
    {"Lưu địa điểm được chia sẻ", "SAVE", {"Mã chia sẻ"}, NULL},
    {"Đăng xuất", "LOGOUT", {NULL}, NULL},
};

static int interactive;
static int useColor;
static const char *cyan = "\033[1;96m";
static const char *pink = "\033[1;95m";
static const char *purple = "\033[1;97;48;5;54m";
static const char *reset = "\033[0m";

enum { SIDEBAR_WIDTH = 18, PREVIEW_WIDTH = 43, FRAME_WIDTH = 64, PREVIEW_ROWS = 2 };

static const char *navigation[] = {"Danh mục", "Chia sẻ", "Sao lưu", "Tài khoản"};

typedef struct {
    char rows[PREVIEW_ROWS][SIZE];
    size_t count;
    size_t records;
} Preview;

static const char *style(const char *code) {
    return useColor ? code : "";
}

static void printSafe(const char *text) {
    for (const unsigned char *p = (const unsigned char *)text; *p; p++)
        putchar(*p < 32 || *p == 127 ? ' ' : *p);
}

static void printPlace(const char *text) {
    size_t digits = strspn(text, "0123456789");
    if (digits && strncmp(text + digits, " | ", 3) == 0) {
        printf("  %s▸ #%.*s%s  ", style(cyan), (int)digits, text, style(reset));
        printSafe(text + digits + 3);
    } else {
        printf("  %s·%s  ", style(pink), style(reset));
        printSafe(text);
    }
    putchar('\n');
}

static const char *columnText(const char *text, int width, int truncate) {
    mbstate_t state = {0};
    size_t remaining = strlen(text);
    while (remaining > 0) {
        wchar_t character;
        size_t bytes = mbrtowc(&character, text, remaining, &state);
        int cells = 1;
        if (bytes == (size_t)-1 || bytes == (size_t)-2) {
            memset(&state, 0, sizeof(state));
            if (width == 0)
                break;
            putchar('?');
            width--;
            text++;
            remaining--;
            continue;
        } else {
            cells = wcwidth(character);
        }
        if (cells > width || (truncate && cells == width && bytes < remaining)) {
            if (truncate && width > 0) {
                putchar('~');
                width--;
            }
            break;
        }
        if (cells >= 0 && (unsigned char)*text >= 32 && *text != 127) {
            fwrite(text, 1, bytes, stdout);
            width -= cells;
        }
        text += bytes;
        remaining -= bytes;
    }
    printf("%*s", width, "");
    return text;
}

static void printColumn(const char *text, int width) {
    columnText(text, width, 1);
}

static int terminalWidth(void) {
    struct winsize size;
    if (!interactive || ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) != 0)
        return 0;
    return size.ws_col < FRAME_WIDTH ? size.ws_col : FRAME_WIDTH;
}

static void border(const char *left, int first, const char *middle, int second,
                   const char *right);
static void panelRow(const char *text, const char *color, int width);
static void messageRow(const char *message, const char *color, int width);

static int screenPanel(const char *title, const char *account,
                       const char *host, int port) {
    if (interactive)
        fputs("\033[2J\033[H", stdout);

    int width = terminalWidth();
    if (width >= 34) {
        char identity[FIELD_SIZE + INET_ADDRSTRLEN + 32];
        snprintf(identity, sizeof(identity), "  %s%s  ·  %s:%d",
                 *account ? "@" : "", *account ? account : "Khách", host, port);
        border("╔", width - 2, "", 0, "╗");
        panelRow("  ◆  NEON ATLAS  ·  Trực tuyến", purple, width);
        panelRow(identity, cyan, width);
        border("╠", width - 2, "", 0, "╣");
        char section[SIZE];
        snprintf(section, sizeof(section), "▸ %s", title);
        messageRow(section, pink, width);
        return width;
    }

    printf("\n  %s  ◆  NEON ATLAS  %s  Quản lý địa điểm\n",
           style(purple), style(reset));
    printf("  %s● Đã kết nối%s  %s:%d  |  ", style("\033[1;92m"), style(reset), host, port);
    if (*account)
        printf("@%s\n", account);
    else
        puts("Khách");
    printf("  %s------------------------------------%s\n\n",
           style(cyan), style(reset));
    printf("  %s%s%s\n\n", style(pink), title, style(reset));
    return 0;
}

static void menuItem(size_t number, const char *title) {
    printf("  %s[%zu]%s  %s\n", style(cyan), number, style(reset), title);
}

static void border(const char *left, int first, const char *middle, int second,
                   const char *right) {
    printf("%s%s", style(cyan), left);
    for (int i = 0; i < first; i++)
        fputs("═", stdout);
    fputs(middle, stdout);
    for (int i = 0; i < second; i++)
        fputs("═", stdout);
    printf("%s%s\n", right, style(reset));
}

static void rail(void) {
    printf("%s║%s", style(cyan), style(reset));
}

static void dashboardRow(const char *left, const char *right, const char *leftColor,
                         const char *rightColor) {
    rail();
    fputs(style(leftColor), stdout);
    printColumn(left, SIDEBAR_WIDTH);
    fputs(style(reset), stdout);
    rail();
    fputs(style(rightColor), stdout);
    printColumn(right, PREVIEW_WIDTH);
    fputs(style(reset), stdout);
    rail();
    putchar('\n');
}

static void panelRow(const char *text, const char *color, int width) {
    rail();
    fputs(style(color), stdout);
    printColumn(text, width - 2);
    fputs(style(reset), stdout);
    rail();
    putchar('\n');
}

static void framedPlace(const char *text, int width) {
    size_t digits = strspn(text, "0123456789");
    char marker[32] = "  ·  ";
    int indent = 5;
    const char *color = pink;
    if (digits && digits <= 20 && strncmp(text + digits, " | ", 3) == 0) {
        snprintf(marker, sizeof(marker), "  ▸ #%.*s  ", (int)digits, text);
        text += digits + 3;
        indent = 7 + (int)digits;
        color = cyan;
    }

    rail();
    printf("%s%s%s", style(color), marker, style(reset));
    text = columnText(text, width - 2 - indent, 0);
    rail();
    putchar('\n');
    while (*text) {
        rail();
        printf("%*s", indent, "");
        text = columnText(text, width - 2 - indent, 0);
        rail();
        putchar('\n');
    }
}

static int isListing(const char *command) {
    return strcmp(command, "LIST") == 0 || strcmp(command, "INBOX") == 0;
}

static int dashboard(const Preview *preview, size_t pending, const char *account,
                      const char *host, int port) {
    char identity[FIELD_SIZE + 32];
    char inbox[48];
    snprintf(identity, sizeof(identity), "  Danh mục địa điểm của @%s", account);
    snprintf(inbox, sizeof(inbox), "  ◆ %zu chia sẻ", pending);
    const char *footer = "  [5] + Thêm      [6] Xóa theo mã      [0] Thoát";
    if (terminalWidth() < FRAME_WIDTH) {
        int width = screenPanel("Địa điểm", account, host, port);
        if (width) {
            border("╠", width - 2, "", 0, "╣");
            for (size_t i = 0; i < preview->count; i++)
                framedPlace(preview->rows[i], width);
            panelRow(inbox, pink, width);
            panelRow("    đang chờ", pink, width);
            border("╠", width - 2, "", 0, "╣");
            panelRow("  [1] Danh mục     [2] Chia sẻ", cyan, width);
            panelRow("  [3] Sao lưu      [4] Tài khoản", cyan, width);
            panelRow("  [5] + Thêm       [6] Xóa theo mã", cyan, width);
            panelRow("  [0] Thoát", pink, width);
            return width;
        }
        for (size_t i = 0; i < preview->count; i++)
            printPlace(preview->rows[i]);
        printf("\n%s%s đang chờ%s\n\n", style(pink), inbox, style(reset));
        puts("  [1] Danh mục     [2] Chia sẻ\n  [3] Sao lưu      [4] Tài khoản");
        puts("  [5] + Thêm       [6] Xóa theo mã\n  [0] Thoát\n");
        return 0;
    }

    fputs("\033[2J\033[H", stdout);
    border("╔", FRAME_WIDTH - 2, "", 0, "╗");
    rail();
    printf("%s", style(purple));
    printColumn("  ◆  NEON ATLAS", 45);
    printf("%s%s", style(reset), style("\033[1;92m"));
    printColumn("● Trực tuyến", FRAME_WIDTH - 47);
    fputs(style(reset), stdout);
    rail();
    putchar('\n');
    panelRow(identity, "", FRAME_WIDTH);
    border("╠", SIDEBAR_WIDTH, "╦", PREVIEW_WIDTH, "╣");
    dashboardRow("▸ [1] Danh mục", "  ĐỊA ĐIỂM", purple, pink);

    char entries[PREVIEW_ROWS][2][SIZE + 8] = {0};
    for (size_t i = 0; i < preview->count; i++) {
        const char *row = preview->rows[i];
        size_t digits = strspn(row, "0123456789");
        const char *name = row + digits;
        if (digits && strncmp(name, " | ", 3) == 0) {
            name += 3;
            const char *details = strstr(name, " | ");
            size_t length = details ? (size_t)(details - name) : strlen(name);
            snprintf(entries[i][0], sizeof(entries[i][0]), "  %s#%.*s  %.*s",
                     i == 0 ? "▸ " : "  ", (int)digits, row, (int)length, name);
            if (details)
                snprintf(entries[i][1], sizeof(entries[i][1]), "       %s", details + 3);
        } else {
            snprintf(entries[i][0], sizeof(entries[i][0]), "  %s", row);
        }
    }
    dashboardRow("  [2] Chia sẻ", "", cyan, "");
    dashboardRow("  [3] Sao lưu", entries[0][0], cyan, cyan);
    dashboardRow("  [4] Tài khoản", entries[0][1], cyan, "");
    dashboardRow("", "", "", "");
    dashboardRow(inbox, entries[1][0], pink, cyan);
    dashboardRow("    đang chờ", entries[1][1], pink, "");
    border("╠", SIDEBAR_WIDTH, "╩", PREVIEW_WIDTH, "╣");
    panelRow(footer, purple, FRAME_WIDTH);
    return FRAME_WIDTH;
}

static void showMenu(const Action *actions, size_t count, int loggedIn, int width) {
    if (width) {
        border("╠", width - 2, "", 0, "╣");
        for (size_t i = 0; i < count; i++) {
            char label[128];
            snprintf(label, sizeof(label), "[%zu] %s", i + 1, actions[i].title);
            messageRow(label, cyan, width);
        }
        panelRow("  [0] Thoát", pink, width);
        return;
    }
    for (size_t i = 0; i < count; i++) {
        if (loggedIn && i == 3)
            puts("\n  Sao lưu");
        if (loggedIn && i == 5)
            puts("\n  Chia sẻ");
        if (loggedIn && i == 8)
            puts("\n  Tài khoản");
        menuItem(i + 1, actions[i].title);
    }
    if (!loggedIn)
        putchar('\n');
    menuItem(0, "Thoát");
    putchar('\n');
}

static void messageRow(const char *message, const char *color, int width) {
    if (!width) {
        fputs("  ", stdout);
        printSafe(message);
        putchar('\n');
        return;
    }
    do {
        rail();
        fputs(style(color), stdout);
        fputs("  ", stdout);
        message = columnText(message, width - 4, 0);
        fputs(style(reset), stdout);
        rail();
        putchar('\n');
    } while (*message);
}

static void closePanel(int width) {
    if (width)
        border("╚", width - 2, "", 0, "╝");
}

static int pauseScreen(int width) {
    if (!interactive)
        return 0;

    if (width) {
        border("╠", width - 2, "", 0, "╣");
        panelRow("  Nhấn Enter để về menu…", pink, width);
        closePanel(width);
    } else {
        fputs("\n  Nhấn Enter để về menu… ", stdout);
    }
    fflush(stdout);
    int c;
    do {
        c = getchar();
    } while (c != '\n' && c != EOF);
    return c == EOF ? -1 : 0;
}

static void inputValue(const char *value, int width) {
    int available = width - 4;
    size_t length = strlen(value);
    if (length > (size_t)available) {
        value += length - (size_t)available;
        while (((unsigned char)*value & 0xc0) == 0x80)
            value++;
    }
    fputs("\033[4G", stdout);
    printColumn(value, available);
    fflush(stdout);
}

static void maskValue(const char *value, char *masked, size_t size) {
    size_t count = 0;
    for (size_t i = 0; value[i] && count + 1 < size; i++) {
        if (((unsigned char)value[i] & 0xc0) != 0x80)
            masked[count++] = '*';
    }
    masked[count] = '\0';
}

static int readFramedValue(char *value, size_t size, int width,
                           const struct termios *original, int mask) {
    size_t length = 0;
    size_t overflow = 0;
    int invalid = 0;
    int key;
    value[0] = '\0';
    while ((key = getchar()) != EOF && key != '\n') {
        if (key == 3 || (key == 4 && length == 0 && overflow == 0))
            break;
        if (key == 21) {
            length = 0;
            overflow = 0;
            invalid = 0;
        } else if (key == 127 || key == '\b') {
            if (overflow) {
                overflow--;
            } else if (length) {
                do {
                    length--;
                } while (length && ((unsigned char)value[length] & 0xc0) == 0x80);
            }
        } else if (!iscntrl((unsigned char)key)) {
            if (length + 1 < size)
                value[length++] = (char)key;
            else
                overflow++;
        } else {
            invalid = 1;
        }
        value[length] = '\0';
        if (mask) {
            char masked[SIZE];
            maskValue(value, masked, sizeof(masked));
            inputValue(masked, width);
        } else {
            inputValue(value, width);
        }
    }
    tcsetattr(STDIN_FILENO, TCSANOW, original);
    fputs("\r\n", stdout);
    if (key == 3)
        raise(SIGINT);
    if (key == 3 || key == 4 || key == EOF)
        return -1;
    if (overflow) {
        messageRow("Dữ liệu quá dài.", pink, width);
        return 0;
    }
    if (invalid) {
        messageRow("Dữ liệu chứa ký tự điều khiển.", pink, width);
        return 0;
    }
    return 1;
}

static int readInput(const char *label, char *value, size_t size, int width) {
    if (width) {
        char heading[SIZE];
        snprintf(heading, sizeof(heading), "%s ›", label);
        messageRow(heading, cyan, width);
        rail();
        printf("\033[%dG", width);
        rail();
        fputs("\033[4G", stdout);
    } else {
        printf("  %s%s%s %s›%s ", style(cyan), label, style(reset), style(pink), style(reset));
    }
    fflush(stdout);

    struct termios original;
    if (width && tcgetattr(STDIN_FILENO, &original) == 0) {
        struct termios editing = original;
        editing.c_lflag &= ~(ICANON | ECHO | ISIG);
        editing.c_cc[VMIN] = 1;
        editing.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSANOW, &editing) == 0)
            return readFramedValue(value, size, width, &original,
                                   strcmp(label, "Mật khẩu") == 0);
    }

    if (!fgets(value, size, stdin))
        return -1;

    size_t length = strcspn(value, "\n");
    if (value[length] != '\n') {
        int c = getchar();
        if (c != '\n') {
            while (c != '\n' && c != EOF)
                c = getchar();
            messageRow("Dữ liệu quá dài.", pink, width);
            return 0;
        }
    }

    value[length] = '\0';
    for (size_t i = 0; i < length; i++) {
        if (iscntrl((unsigned char)value[i])) {
            messageRow("Dữ liệu chứa ký tự điều khiển.", pink, width);
            return 0;
        }
    }
    return 1;
}

static int exchange(int fd, char *request, char *account, const char *username,
                    Preview *preview, int frameWidth) {
    if (transferFrame(fd, request, 1) < 0)
        return -1;

    int listing = isListing(request);
    if (frameWidth) {
        border("╠", frameWidth - 2, "", 0, "╣");
        panelRow(listing ? "  MÃ · TÊN | DANH MỤC | ĐỊA CHỈ" : "  Kết quả",
                 purple, frameWidth);
    } else if (!preview && listing)
        printf("  %sMÃ  ·  TÊN  |  DANH MỤC  |  ĐỊA CHỈ%s\n", style(purple), style(reset));
    else if (!preview)
        printf("\n  %sKết quả%s\n", style(pink), style(reset));
    char reply[SIZE];
    while (transferFrame(fd, reply, 0) == 0) {
        if (reply[0] == 'E')
            return 0;
        if (preview) {
            size_t digits = strspn(reply + 1, "0123456789");
            if (digits && strncmp(reply + 1 + digits, " | ", 3) == 0)
                preview->records++;
            if (preview->count < PREVIEW_ROWS) {
                snprintf(preview->rows[preview->count], SIZE, "%s", reply + 1);
                preview->count++;
            }
            continue;
        }
        if (reply[0] == 'L')
            snprintf(account, FIELD_SIZE, "%s", username);
        if (reply[0] == 'O')
            account[0] = '\0';

        if (listing) {
            if (frameWidth)
                framedPlace(reply + 1, frameWidth);
            else
                printPlace(reply + 1);
            continue;
        }
        messageRow(reply + 1, cyan, frameWidth);
    }
    return -1;
}

static int runAction(int fd, const Action *action, char *account, int frameWidth) {
    char value[FIELD_SIZE];
    if (frameWidth && (action->confirmation || action->fields[0]))
        border("╠", frameWidth - 2, "", 0, "╣");
    if (action->confirmation) {
        messageRow(action->confirmation, pink, frameWidth);
        int input = readInput("Tiếp tục (y/n)", value, sizeof(value), frameWidth);
        if (input < 0) {
            closePanel(frameWidth);
            return -1;
        }
        if (!input || (strcmp(value, "y") != 0 && strcmp(value, "Y") != 0)) {
            messageRow("Đã hủy phục hồi.", pink, frameWidth);
            return pauseScreen(frameWidth);
        }
    }

    char request[SIZE] = {0};
    char username[FIELD_SIZE] = {0};
    size_t length = (size_t)snprintf(request, sizeof(request), "%s", action->command);
    for (int i = 0; i < 3 && action->fields[i]; i++) {
        int input = readInput(action->fields[i], value, sizeof(value), frameWidth);
        if (input < 0) {
            closePanel(frameWidth);
            return -1;
        }
        if (!input)
            return pauseScreen(frameWidth);

        if (i == 0 && strcmp(action->command, "LOGIN") == 0)
            snprintf(username, sizeof(username), "%s", value);

        length += (size_t)snprintf(request + length, sizeof(request) - length,
                                   "\t%s", value);
    }

    int status = exchange(fd, request, account, username, NULL, frameWidth);
    if (status < 0) {
        if (frameWidth)
            messageRow("Mất kết nối với server.", pink, frameWidth);
        else
            fputs("\n  Mất kết nối với server.\n", stderr);
        closePanel(frameWidth);
        return 1;
    }
    return pauseScreen(frameWidth);
}

static int dashboardAction(int choice, const char *account, const char *host, int port,
                           const Action **action) {
    if (choice == 1 || choice >= 5) {
        *action = &directoryActions[choice == 1 ? 0 : choice - 4];
        return 1;
    }

    const size_t first[] = {5, 3, 8};
    const size_t count[] = {3, 2, 1};
    size_t group = (size_t)(choice - 2);
    int width = screenPanel(navigation[choice - 1], account, host, port);
    if (width) {
        border("╠", width - 2, "", 0, "╣");
        for (size_t i = 0; i < count[group]; i++) {
            char label[128];
            snprintf(label, sizeof(label), "[%zu] %s", i + 1,
                     directoryActions[first[group] + i].title);
            messageRow(label, cyan, width);
        }
        border("╠", width - 2, "", 0, "╣");
        panelRow("  [0] Về tổng quan", pink, width);
    } else {
        for (size_t i = 0; i < count[group]; i++)
            menuItem(i + 1, directoryActions[first[group] + i].title);
        menuItem(0, "Về tổng quan");
    }

    while (1) {
        char value[16];
        int input = readInput("Chọn mục", value, sizeof(value), width);
        if (input < 0) {
            closePanel(width);
            return -1;
        }
        if (input && strlen(value) == 1) {
            if (value[0] == '0') {
                closePanel(width);
                return 0;
            }
            if (value[0] >= '1' && (size_t)(value[0] - '0') <= count[group]) {
                *action = &directoryActions[first[group] + (size_t)(value[0] - '1')];
                closePanel(width);
                return 1;
            }
        }
        messageRow("Hãy nhập một số có trong menu.", pink, width);
    }
}

int main(int argc, char *argv[]) {
    setlocale(LC_CTYPE, "");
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

    const char *term = getenv("TERM");
    interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO) &&
                  term && *term && strcmp(term, "dumb") != 0;
    useColor = interactive && !getenv("NO_COLOR");

    char account[FIELD_SIZE] = {0};
    int result = 0;
    while (1) {
        int loggedIn = *account != '\0';
        const Action *actions = loggedIn ? directoryActions : accountActions;
        size_t count = loggedIn ? sizeof(directoryActions) / sizeof(directoryActions[0])
                                : sizeof(accountActions) / sizeof(accountActions[0]);
        int showDashboard = loggedIn && interactive;
        int width;
        if (showDashboard) {
            char request[SIZE] = "LIST";
            Preview preview = {0};
            char inboxRequest[SIZE] = "INBOX";
            Preview inbox = {0};
            if (exchange(fd, request, account, NULL, &preview, 0) < 0 ||
                exchange(fd, inboxRequest, account, NULL, &inbox, 0) < 0) {
                fputs("\n  Mất kết nối với server.\n", stderr);
                result = 1;
                break;
            }
            width = dashboard(&preview, inbox.records, account, argv[1], port);
            count = 6;
        } else {
            width = screenPanel(loggedIn ? "Danh mục cá nhân" : "Chào mừng", account, argv[1], port);
            showMenu(actions, count, loggedIn, width);
        }

        char choice[16];
        int input = readInput("Chọn mục", choice, sizeof(choice), width);
        if (input < 0 || (input > 0 && strcmp(choice, "0") == 0)) {
            closePanel(width);
            break;
        }

        if (!input || strlen(choice) != 1 || choice[0] < '1' || choice[0] > '0' + (int)count) {
            if (input)
                messageRow("Hãy nhập một số có trong menu.", pink, width);
            if (pauseScreen(width) < 0)
                break;
            continue;
        }

        closePanel(width);
        const Action *action;
        if (showDashboard) {
            input = dashboardAction(choice[0] - '0', account, argv[1], port, &action);
            if (input < 0)
                break;
            if (!input)
                continue;
        } else {
            action = &actions[choice[0] - '1'];
        }
        width = screenPanel(action->title, account, argv[1], port);
        input = runAction(fd, action, account, width);
        if (input != 0) {
            result = input > 0;
            break;
        }
    }

    close(fd);
    return result;
}
