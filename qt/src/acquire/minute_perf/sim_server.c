/* Modbus TCP 从站：给分钟级性能测试提供测点。
 * 协议栈来自开源库 libmodbus 3.1.11（LGPL-2.1，https://github.com/stephane/libmodbus）。
 * 本文件是仓库自己的从站，不拷贝 libmodbus 源码。只监听回环地址。
 *
 * 测点平分在两个地址空间里，因为一张 Modbus 表最多 65536 个寄存器：
 *   前一半：从站 1，功能码 3，保持寄存器，地址从 0 起
 *   后一半：从站 1，功能码 4，输入寄存器，地址从 0 起
 * 控制口每收到一行 "minute N"，就把全部寄存器换成该分钟的值。
 */

#include <modbus/modbus.h>

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

enum { kPeriod = 1440, kBacklog = 1 };

struct Shared {
    modbus_mapping_t* map;
    pthread_mutex_t mutex;
    int half;
    int control_fd;
};

static uint16_t point_value(int point, int minute)
{
    const int angle = (minute + (point % kPeriod)) % kPeriod;
    const int tri = angle < 720 ? angle : kPeriod - angle;
    const int base = (point % 500) * 10;
    return (uint16_t)(base + tri);
}

static void fill_minute(struct Shared* shared, int minute)
{
    int i;
    for (i = 0; i < shared->half; ++i) {
        shared->map->tab_registers[i] = point_value(i, minute);
        shared->map->tab_input_registers[i] = point_value(shared->half + i, minute);
    }
}

static int write_all(int fd, const char* data, size_t size)
{
    size_t sent = 0;
    while (sent < size) {
        const ssize_t n = write(fd, data + sent, size - sent);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

static void* control_main(void* arg)
{
    struct Shared* shared = (struct Shared*)arg;
    const int client = accept(shared->control_fd, NULL, NULL);
    if (client < 0) {
        return NULL;
    }
    char line[64];
    int used = 0;
    for (;;) {
        char ch = 0;
        const ssize_t n = read(client, &ch, 1);
        if (n == 0) {
            break;
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (ch != '\n') {
            if (used < (int)sizeof(line) - 1) {
                line[used++] = ch;
            }
            continue;
        }
        line[used] = '\0';
        used = 0;
        int minute = -1;
        if (sscanf(line, "minute %d", &minute) != 1 || minute < 0 || minute >= kPeriod) {
            if (write_all(client, "err\n", 4) != 0) {
                break;
            }
            continue;
        }
        pthread_mutex_lock(&shared->mutex);
        fill_minute(shared, minute);
        pthread_mutex_unlock(&shared->mutex);
        char reply[32];
        const int length = snprintf(reply, sizeof(reply), "ok %d\n", minute);
        if (length < 0 || write_all(client, reply, (size_t)length) != 0) {
            break;
        }
    }
    close(client);
    return NULL;
}

static int listen_loopback(int port)
{
    const int fd = socket(PF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    if (fd < 0) {
        return -1;
    }
    const int enable = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable)) != 0) {
        close(fd);
        return -1;
    }
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) != 0 || listen(fd, kBacklog) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int parse_port(const char* text, int* out)
{
    char* end = NULL;
    const long value = strtol(text, &end, 10);
    if (end == text || *end != '\0' || value < 1 || value > 65535) {
        return -1;
    }
    *out = (int)value;
    return 0;
}

int main(int argc, char** argv)
{
    if (argc != 4) {
        fprintf(stderr, "用法：minute_sim_server 采集口 控制口 测点数\n");
        return 2;
    }
    int modbus_port = 0;
    int control_port = 0;
    if (parse_port(argv[1], &modbus_port) != 0 || parse_port(argv[2], &control_port) != 0
        || modbus_port == control_port) {
        fprintf(stderr, "端口无效\n");
        return 2;
    }
    char* end = NULL;
    const long points = strtol(argv[3], &end, 10);
    if (end == argv[3] || *end != '\0' || points < 2 || (points % 2) != 0 || points / 2 > 65535) {
        fprintf(stderr, "测点数须为偶数，且每一半不超过 65535\n");
        return 2;
    }

    signal(SIGPIPE, SIG_IGN);

    struct Shared shared;
    memset(&shared, 0, sizeof(shared));
    shared.half = (int)(points / 2);
    shared.map = modbus_mapping_new(0, 0, shared.half, shared.half);
    if (shared.map == NULL) {
        fprintf(stderr, "分配寄存器失败：%s\n", modbus_strerror(errno));
        return 1;
    }
    if (pthread_mutex_init(&shared.mutex, NULL) != 0) {
        modbus_mapping_free(shared.map);
        return 1;
    }
    fill_minute(&shared, 0);

    /* libmodbus 的 inet_pton 只接受数字地址。这里拼回环地址，不写站名。 */
    char loopback[16];
    snprintf(loopback, sizeof(loopback), "%d.%d.%d.%d", 127, 0, 0, 1);
    modbus_t* ctx = modbus_new_tcp(loopback, modbus_port);
    if (ctx == NULL) {
        fprintf(stderr, "建立 Modbus 上下文失败：%s\n", modbus_strerror(errno));
        pthread_mutex_destroy(&shared.mutex);
        modbus_mapping_free(shared.map);
        return 1;
    }
    int listen_fd = modbus_tcp_listen(ctx, kBacklog);
    if (listen_fd < 0) {
        fprintf(stderr, "采集口监听失败：%s\n", modbus_strerror(errno));
        modbus_free(ctx);
        pthread_mutex_destroy(&shared.mutex);
        modbus_mapping_free(shared.map);
        return 1;
    }
    shared.control_fd = listen_loopback(control_port);
    if (shared.control_fd < 0) {
        fprintf(stderr, "控制口监听失败：%s\n", strerror(errno));
        close(listen_fd);
        modbus_free(ctx);
        pthread_mutex_destroy(&shared.mutex);
        modbus_mapping_free(shared.map);
        return 1;
    }

    printf("ready points=%ld modbus=%d control=%d libmodbus=%s\n", points, modbus_port,
        control_port, LIBMODBUS_VERSION_STRING);
    fflush(stdout);

    pthread_t control_thread;
    if (pthread_create(&control_thread, NULL, control_main, &shared) != 0) {
        fprintf(stderr, "控制线程失败\n");
        close(shared.control_fd);
        close(listen_fd);
        modbus_free(ctx);
        pthread_mutex_destroy(&shared.mutex);
        modbus_mapping_free(shared.map);
        return 1;
    }

    if (modbus_tcp_accept(ctx, &listen_fd) < 0) {
        fprintf(stderr, "接受采集连接失败：%s\n", modbus_strerror(errno));
        close(shared.control_fd);
        close(listen_fd);
        modbus_free(ctx);
        pthread_mutex_destroy(&shared.mutex);
        modbus_mapping_free(shared.map);
        return 1;
    }

    for (;;) {
        uint8_t query[MODBUS_TCP_MAX_ADU_LENGTH];
        const int rc = modbus_receive(ctx, query);
        if (rc < 0) {
            break;
        }
        if (rc > 0) {
            pthread_mutex_lock(&shared.mutex);
            modbus_reply(ctx, query, rc, shared.map);
            pthread_mutex_unlock(&shared.mutex);
        }
    }

    close(shared.control_fd);
    pthread_join(control_thread, NULL);
    close(listen_fd);
    modbus_close(ctx);
    modbus_free(ctx);
    pthread_mutex_destroy(&shared.mutex);
    modbus_mapping_free(shared.map);
    return 0;
}
