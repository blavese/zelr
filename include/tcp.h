#pragma once
#include "types.h"
#include "net.h"

/* How many connections this machine can hold open at once.
 *
 * It was one. Not one per program -- one, for the whole machine, in file
 * level variables: `tcp_connect` had nowhere to put a second connection and
 * `tcp_input` had nothing to match an arriving segment against except the
 * only connection there was. A page and its pictures were fetched strictly
 * one after another, nothing could ask the network for anything while a
 * page was loading, and two programs could not both be online.
 *
 * Six because a page with a stylesheet and a handful of images is the case
 * this is for, and because every one of them holds a receive buffer of
 * sixty four kilobytes. */
#define TCP_MAX 6

/* Opens one and waits for the handshake. Returns a handle, or -1: there is
   no connection to talk about when it fails, which is why this does not
   return a bool and take the handle separately. */
int  tcp_open(ipv4_t ip, u16 port, u32 timeout_ms);

/* How long a connection is waited for: ten seconds. It was six, and a server
   slow to take connections (badssl.com took seven on 2026-11-20, and failed
   three gates) was "could not connect" here and answered everywhere else.
   Windows waits about twenty one. It stays under the browser's twelve
   seconds of quiet before it gives up on a request (fetch.h WJ_QUIET), so a
   page is told the kernel's answer rather than hanging up first. */
#define TCP_CONNECT_MS 10000

bool tcp_send(int h, const void *data, u16 len);

/* Hands over what has arrived and takes it out of the buffer, so reading in
   a loop walks through the answer rather than returning its first piece over
   and over. Returns as soon as there is anything. */
u32  tcp_recv(int h, u8 *out, u32 cap, u32 timeout_ms);

/* Nothing more is coming. A read of nothing means the end of the answer only
   when this is true, and otherwise means nothing arrived in time. */
bool tcp_ended(int h);
int  tcp_state_code(int h);

void tcp_close(int h);
bool tcp_connected(int h);

/* Every connection the task with this pid opened, given back without waiting
   for the other end. For a task that has been ended from outside, which will
   never close them itself. */
void tcp_abandon(u32 pid);

/* A connection opened by one task (the kernel's connecting task) handed to
   the program it was opened for, so that ending the program lets it go. */
void tcp_give_to(int h, u32 pid);

/* Totals since boot across every connection, which is what /sys/net is
   about: a count that resets when a connection closes says nothing about a
   machine's link. */
u32  tcp_resets(void);
u32  tcp_out_of_order(void);
u32  tcp_retransmits(void);

/* How many are open, for anything that reports on the machine. */
u32  tcp_open_count(void);

/* Resends whatever is outstanding on every open connection once its timer
   expires. Called from any loop that is waiting on the network. */
void tcp_pump(void);

void tcp_input(ipv4_t src, const u8 *p, u16 len);

/* For the self test: a connection with no wire under it, open and silent, and
   segments handed to its receive side by hand at offsets from where it
   starts. tcp_test_next says how far it has acknowledged. */
int  tcp_test_open(void);
bool tcp_test_fast_close(bool complete);
void tcp_test_segment(int h, u32 off, const char *data, u16 len, bool fin);
u32  tcp_test_next(int h);
void tcp_test_close(int h);

/* A connection asked for with no wire under it, through the same wait as
   tcp_open's, and answered after answer_ms by a task of its own (0: never).
   Whether it was made. */
bool tcp_test_connect(u32 timeout_ms, u32 answer_ms);
