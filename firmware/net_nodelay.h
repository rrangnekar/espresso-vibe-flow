#pragma once
// Turn off Nagle's algorithm on the device's open TCP sockets (web page event stream and requests).
// The web server sends each state change as its own small packet; with Nagle on, each one waits for
// the previous one's acknowledgement, which the browser delays by ~0.2 s, so the page got only
// ~5 events/s and fell seconds behind after a profile change. Called once a second from core.yaml.
#include "lwip/sockets.h"

inline void tcp_nodelay_all() {
  for (int fd = LWIP_SOCKET_OFFSET; fd < LWIP_SOCKET_OFFSET + CONFIG_LWIP_MAX_SOCKETS; fd++) {
    int v = 0;
    socklen_t len = sizeof(v);
    if (lwip_getsockopt(fd, SOL_SOCKET, SO_TYPE, &v, &len) != 0 || v != SOCK_STREAM)
      continue;  // not open, or not TCP
    len = sizeof(v);
    if (lwip_getsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &v, &len) != 0 || v)
      continue;  // listening socket (refuses), or already set
    const int one = 1;
    lwip_setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
  }
}
