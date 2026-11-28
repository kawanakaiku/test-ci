/* IPv4・IPv6 のループバックで Winsock の制御メッセージを調べる。 */
#define _WIN32_WINNT 0x0a00
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef IP_RECVTOS
#define IP_RECVTOS 40
#endif
#ifndef IP_RECVECN
#define IP_RECVECN 50
#endif
#ifndef IP_ECN
#define IP_ECN 50
#endif
#ifndef IPV6_RECVTCLASS
#define IPV6_RECVTCLASS 40
#endif
#ifndef IPV6_RECVECN
#define IPV6_RECVECN 50
#endif
#ifndef IPV6_ECN
#define IPV6_ECN 50
#endif

enum { PKT = 1, TOS = 2, ECN = 4 };
enum { CONTROL_SIZE = 256, GUARD_SIZE = 32 };

struct family {
    int af, level, pktinfo, recv_tos, tos, recv_ecn, ecn;
    const char *loopback;
};

static const struct family families[] = {
    {AF_INET, IPPROTO_IP, IP_PKTINFO, IP_RECVTOS, IP_TOS, IP_RECVECN, IP_ECN, "127.0.0.1"},
    {AF_INET6, IPPROTO_IPV6, IPV6_PKTINFO, IPV6_RECVTCLASS, IPV6_TCLASS, IPV6_RECVECN, IPV6_ECN, "::1"},
};

static FILE *out;
static unsigned short native_port;

static int socket_error(int rc)
{
    return rc == SOCKET_ERROR ? WSAGetLastError() : 0;
}

static void note_error(const char *operation)
{
    fprintf(out, "error op=%s wsa=%d\n", operation, WSAGetLastError());
}

static void set_option(SOCKET socket, const struct family *f, const char *name, int opt, int value)
{
    int state = -1, size = sizeof(state);
    int rc = setsockopt(socket, f->level, opt, (const char *)&value, sizeof(value));
    int error = socket_error(rc);
    int get = getsockopt(socket, f->level, opt, (char *)&state, &size);
    fprintf(out, "opt %s value=%d rc=%d err=%d get=%d geterr=%d state=%d\n",
            name, value, rc, error, get, socket_error(get), state);
}

static void print_control(const struct family *f, const unsigned char *control, size_t length)
{
    size_t offset = 0, header_size = WSA_CMSG_LEN(0);

    while (offset + sizeof(WSACMSGHDR) <= length)
    {
        WSACMSGHDR header;
        const unsigned char *data = control + offset + header_size;

        memcpy(&header, control + offset, sizeof(header));
        fprintf(out, "cmsg offset=%zu level=%d type=%d len=%zu", offset, header.cmsg_level,
                header.cmsg_type, (size_t)header.cmsg_len);
        if (header.cmsg_len < header_size || header.cmsg_len > length - offset)
        {
            fputs(" invalid_length\n", out);
            return;
        }

        size_t bytes = header.cmsg_len - header_size;
        if (header.cmsg_level == f->level && header.cmsg_type == f->pktinfo)
        {
            char address[INET6_ADDRSTRLEN];
            if (f->af == AF_INET && bytes >= sizeof(IN_PKTINFO))
            {
                IN_PKTINFO info;
                memcpy(&info, data, sizeof(info));
                fprintf(out, " addr=%s if=%lu", inet_ntop(f->af, &info.ipi_addr, address, sizeof(address)),
                        (unsigned long)info.ipi_ifindex);
            }
            if (f->af == AF_INET6 && bytes >= sizeof(IN6_PKTINFO))
            {
                IN6_PKTINFO info;
                memcpy(&info, data, sizeof(info));
                fprintf(out, " addr=%s if=%lu", inet_ntop(f->af, &info.ipi6_addr, address, sizeof(address)),
                        (unsigned long)info.ipi6_ifindex);
            }
        }
        if (header.cmsg_level == f->level && (header.cmsg_type == f->tos || header.cmsg_type == f->ecn)
            && bytes >= sizeof(int))
        {
            int value;
            memcpy(&value, data, sizeof(value));
            fprintf(out, " value=%d", value);
        }
        fputs(" raw=", out);
        for (size_t i = 0; i < bytes; ++i)
            fprintf(out, "%02x", data[i]);
        fputc('\n', out);
        offset += WSA_CMSG_SPACE(bytes);
    }
}

static void receive_packet(const struct family *f, SOCKET tx, SOCKET rx, LPFN_WSARECVMSG recvmsg,
                           int traffic, DWORD capacity)
{
    union { WSACMSGHDR align; unsigned char bytes[CONTROL_SIZE + GUARD_SIZE]; } control;
    const char sent[] = "udp-cmsg";
    char received[sizeof(sent)] = {0};
    WSABUF payload = {sizeof(received), received};
    WSAMSG msg = {NULL, 0, &payload, 1, {capacity, (char *)control.bytes}, 0};
    DWORD count = 0xdeadbeef;
    int rc, err, guard = 1;

    memset(control.bytes, 0xa5, sizeof(control.bytes));
    if (f->af == AF_INET6 && native_port)
    {
        SOCKADDR_IN6 native = {0};
        char request = (char)traffic;
        native.sin6_family = AF_INET6;
        native.sin6_port = htons(native_port);
        inet_pton(AF_INET6, "::1", &native.sin6_addr);
        if (sendto(rx, &request, sizeof(request), 0, (SOCKADDR *)&native, sizeof(native)) != sizeof(request))
        {
            note_error("request_native_ipv6");
            return;
        }
    }
    else
    {
        if (setsockopt(tx, f->level, f->tos, (const char *)&traffic, sizeof(traffic)) == SOCKET_ERROR)
            note_error("send_traffic_class");
        if (send(tx, sent, sizeof(sent), 0) != sizeof(sent))
        {
            note_error("send");
            return;
        }
    }

    rc = recvmsg(rx, &msg, &count, NULL, NULL);
    err = socket_error(rc);
    for (size_t i = capacity; i < sizeof(control.bytes); ++i)
        if (control.bytes[i] != 0xa5) guard = 0;

    fprintf(out, "recv traffic=%d cap=%lu rc=%d err=%d flags=%#lx ctrunc=%d bytes=%lu payload=%d ctl=%lu guard=%d\n",
            traffic, (unsigned long)capacity, rc, err, (unsigned long)msg.dwFlags,
            !!(msg.dwFlags & MSG_CTRUNC), (unsigned long)count,
            !memcmp(received, sent, sizeof(sent)), (unsigned long)msg.Control.len, guard);
    if ((rc == 0 || err == WSAEMSGSIZE) && msg.Control.len <= capacity)
        print_control(f, control.bytes, msg.Control.len);
    else if (msg.Control.len > capacity)
        fputs("invalid_control_length\n", out);
}

static void run_case(const struct family *f, const char *name, unsigned enable, unsigned disable, int short_buffers)
{
    GUID guid = WSAID_WSARECVMSG;
    SOCKADDR_STORAGE addr = {0};
    int addrlen, timeout_ms = 1200;
    DWORD count;
    LPFN_WSARECVMSG recvmsg;
    SOCKET rx = INVALID_SOCKET, tx = INVALID_SOCKET;

    fprintf(out, "case af=%s name=%s\n", f->loopback, name);
    if (f->af == AF_INET)
    {
        SOCKADDR_IN *v4 = (SOCKADDR_IN *)&addr;
        v4->sin_family = AF_INET;
        inet_pton(AF_INET, f->loopback, &v4->sin_addr);
        addrlen = sizeof(*v4);
    }
    else
    {
        SOCKADDR_IN6 *v6 = (SOCKADDR_IN6 *)&addr;
        v6->sin6_family = AF_INET6;
        inet_pton(AF_INET6, f->loopback, &v6->sin6_addr);
        addrlen = sizeof(*v6);
    }

    rx = socket(f->af, SOCK_DGRAM, IPPROTO_UDP);
    if (rx == INVALID_SOCKET) { note_error("socket_rx"); goto done; }
    tx = socket(f->af, SOCK_DGRAM, IPPROTO_UDP);
    if (tx == INVALID_SOCKET) { note_error("socket_tx"); goto done; }
    if (setsockopt(rx, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout_ms, sizeof(timeout_ms)))
    { note_error("SO_RCVTIMEO"); goto done; }
    if (bind(rx, (SOCKADDR *)&addr, addrlen)) { note_error("bind"); goto done; }
    if (getsockname(rx, (SOCKADDR *)&addr, &addrlen)) { note_error("getsockname"); goto done; }
    if (connect(tx, (SOCKADDR *)&addr, addrlen)) { note_error("connect"); goto done; }
    if (WSAIoctl(rx, SIO_GET_EXTENSION_FUNCTION_POINTER, &guid, sizeof(guid),
                 &recvmsg, sizeof(recvmsg), &count, NULL, NULL))
    { note_error("WSAIoctl"); goto done; }

    if (enable & PKT) set_option(rx, f, "pktinfo", f->pktinfo, 1);
    if (enable & TOS) set_option(rx, f, "recv_tos", f->recv_tos, 1);
    if (enable & ECN) set_option(rx, f, "recv_ecn", f->recv_ecn, 1);
    if (disable)
    {
        receive_packet(f, tx, rx, recvmsg, 0x2a, CONTROL_SIZE);
        if (disable & TOS) set_option(rx, f, "recv_tos", f->recv_tos, 0);
        if (disable & ECN) set_option(rx, f, "recv_ecn", f->recv_ecn, 0);
    }

    receive_packet(f, tx, rx, recvmsg, 0x2a, CONTROL_SIZE);
    receive_packet(f, tx, rx, recvmsg, 0x29, CONTROL_SIZE);

    if (short_buffers)
    {
        DWORD pkt = f->af == AF_INET ? sizeof(IN_PKTINFO) : sizeof(IN6_PKTINFO);
        DWORD sizes[] = {0, 1, WSA_CMSG_LEN(0) - 1, WSA_CMSG_LEN(0),
                         WSA_CMSG_LEN(pkt) - 1, WSA_CMSG_LEN(pkt), WSA_CMSG_SPACE(pkt),
                         WSA_CMSG_SPACE(pkt) + WSA_CMSG_LEN(sizeof(int)),
                         WSA_CMSG_SPACE(pkt) + WSA_CMSG_SPACE(sizeof(int)),
                         WSA_CMSG_SPACE(pkt) + 2 * WSA_CMSG_SPACE(sizeof(int))};
        for (size_t i = 0; i < sizeof(sizes) / sizeof(*sizes); ++i)
            if (i == 0 || sizes[i] != sizes[i - 1])
                receive_packet(f, tx, rx, recvmsg, 0x2a, sizes[i]);
    }

done:
    if (tx != INVALID_SOCKET) closesocket(tx);
    if (rx != INVALID_SOCKET) closesocket(rx);
}

static void run_suite(void)
{
    for (size_t i = 0; i < sizeof(families) / sizeof(*families); ++i)
    {
        const struct family *f = &families[i];
        run_case(f, "none", 0, 0, 0);
        run_case(f, "pktinfo", PKT, 0, 0);
        run_case(f, "tos", TOS, 0, 0);
        run_case(f, "ecn", ECN, 0, 0);
        run_case(f, "all", PKT | TOS | ECN, 0, 0);
        run_case(f, "disable-tos", TOS | ECN, TOS, 0);
        run_case(f, "disable-ecn", TOS | ECN, ECN, 0);
        run_case(f, "short-pktinfo", PKT, 0, 1);
        run_case(f, "short-all", PKT | TOS | ECN, 0, 1);
    }
}

int main(int argc, char **argv)
{
    WSADATA wsa;
    unsigned long repetitions = 1;
    int rc;

    if (argc > 3)
    {
        char *end;
        repetitions = strtoul(argv[3], &end, 10);
        if (!repetitions || repetitions > 100 || *end) return 2;
    }
    if (argc > 2)
    {
        char *end;
        unsigned long value = strtoul(argv[2], &end, 10);
        /* 0: no native IPv6 sender (Winsock sends both), so that the repetitions can be given alone */
        if (value > 65535 || *end) return 2;
        native_port = (unsigned short)value;
    }
    out = argc > 1 && strcmp(argv[1], "-") ? fopen(argv[1], "wb") : stdout;
    if (!out) return 2;
    fprintf(out, "abi bits=%zu cmsg_header=%zu cmsg_space_int=%zu\n",
            sizeof(void *) * 8, sizeof(WSACMSGHDR), (size_t)WSA_CMSG_SPACE(sizeof(int)));
    if (native_port) fputs("ipv6_sender=native\n", out);
    if ((rc = WSAStartup(MAKEWORD(2, 2), &wsa)))
    {
        fprintf(out, "error op=WSAStartup wsa=%d\n", rc);
        return 2;
    }

    for (unsigned long iteration = 0; iteration < repetitions; ++iteration)
    {
        if (repetitions > 1) fprintf(out, "iteration=%lu\n", iteration + 1);
        run_suite();
    }
    WSACleanup();
    fputs("done\n", out);
    return fclose(out) ? 2 : 0;
}
