/*
 * ENet drops unreliable packets when Wi-Fi timing gets uneven. That is meant to
 * protect slow connections, but here the only such packets are small motion
 * updates, and dropping them makes the gyro stutter or freeze. The Makefile
 * redirects ENet's throttle to this function, so it never kicks in.
 */
#include <enet/enet.h>

int __wrap_enet_peer_throttle(ENetPeer *peer, enet_uint32 rtt) { return 0; }
