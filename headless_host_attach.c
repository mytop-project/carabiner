// Connect to the launcher-owned one-shot descriptor broker, receive one
// connected Unix stream endpoint, and exec the same Carabiner compositor.
// The launcher must authorize this exact process with SO_PEERCRED before
// sending its socketpair endpoint; an ordinary Wayland path is not accepted.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#ifndef MYTOP_COMPOSITOR_PATH
#define MYTOP_COMPOSITOR_PATH "/usr/bin/mytop-compositor"
#endif

static bool parse_number(const char *text, long *number) {
    char *end;
    errno = 0;
    *number = strtol(text, &end, 10);
    return !errno && *end == '\0' && end != text && *number >= 0 && *number <= INT_MAX;
}

static int receive_endpoint(int broker) {
    char byte = 0;
    struct iovec iov = {.iov_base=&byte,.iov_len=1};
    union { struct cmsghdr align; char bytes[CMSG_SPACE(sizeof(int) * 4)]; } control;
    struct msghdr message = {.msg_iov=&iov,.msg_iovlen=1,
        .msg_control=control.bytes,.msg_controllen=sizeof(control.bytes)};
    ssize_t count = recvmsg(broker,&message,MSG_CMSG_CLOEXEC);
    int fd = -1;
    bool valid = count == 1 && byte == 'W' && !(message.msg_flags & (MSG_TRUNC|MSG_CTRUNC));
    for (struct cmsghdr *c=CMSG_FIRSTHDR(&message); c; c=CMSG_NXTHDR(&message,c)) {
        if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS || c->cmsg_len < CMSG_LEN(0)) {
            valid = false; continue;
        }
        size_t bytes = c->cmsg_len - CMSG_LEN(0);
        if (bytes != sizeof(int)) valid = false;
        for (size_t n=0;n<bytes/sizeof(int);n++) {
            int received;
            memcpy(&received,(char *)CMSG_DATA(c)+n*sizeof(int),sizeof(int));
            if (fd >= 0) { close(received); valid=false; }
            else fd=received;
        }
    }
    struct sockaddr_storage peer;
    socklen_t peer_len=sizeof(peer);
    int type=0; socklen_t type_len=sizeof(type);
    if (!valid || fd<0 || getsockopt(fd,SOL_SOCKET,SO_TYPE,&type,&type_len)<0
        || type!=SOCK_STREAM || getpeername(fd,(struct sockaddr *)&peer,&peer_len)<0
        || peer.ss_family!=AF_UNIX) {
        if(fd>=0)close(fd);
        return -1;
    }
    if (fd < 3) {
        int moved = fcntl(fd,F_DUPFD_CLOEXEC,3);
        close(fd); fd=moved;
    }
    return fd;
}

int main(int argc, char **argv) {
    long expected_uid, expected_pid;
    if (argc != 4 || !parse_number(argv[2],&expected_uid) || !parse_number(argv[3],&expected_pid)) {
        fprintf(stderr,"Usage: mytop-host-attach BROKER_PATH BROKER_UID BROKER_PID\n"); return EXIT_FAILURE;
    }
    struct sockaddr_un address={.sun_family=AF_UNIX};
    if(argv[1][0]!='/' || strlen(argv[1])>=sizeof(address.sun_path)) return EXIT_FAILURE;
    memcpy(address.sun_path,argv[1],strlen(argv[1])+1);
    int broker=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);
    if(broker<0)return EXIT_FAILURE;
    const struct timeval timeout={.tv_sec=15};
    if(setsockopt(broker,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout))<0 ||
        connect(broker,(struct sockaddr *)&address,sizeof(address))<0) {
        perror("connect host broker"); close(broker); return EXIT_FAILURE;
    }
    struct ucred cred; socklen_t len=sizeof(cred);
    // PID 0 explicitly means the Android broker is outside this PID namespace.
    // It is not a wildcard. The Android side also authenticates our exact PID.
    if(getsockopt(broker,SOL_SOCKET,SO_PEERCRED,&cred,&len)<0 || len!=sizeof(cred)
        || cred.uid!=(uid_t)expected_uid || cred.pid!=(pid_t)expected_pid) {
        fputs("Unexpected host broker identity\n",stderr); close(broker); return EXIT_FAILURE;
    }
    int fd=receive_endpoint(broker);
    close(broker);
    if(fd<0 || fcntl(fd,F_SETFD,0)<0) {
        if(fd>=0)close(fd);
        fputs("Missing connected host descriptor\n",stderr); return EXIT_FAILURE;
    }
    char descriptor[32]; snprintf(descriptor,sizeof(descriptor),"%d",fd);
    execl(MYTOP_COMPOSITOR_PATH,MYTOP_COMPOSITOR_PATH,"--headless-host-fd",descriptor,(char *)NULL);
    perror("exec compositor"); close(fd); return EXIT_FAILURE;
}
