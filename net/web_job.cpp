/*
 * MIT License
 *
 * Copyright (c) 2026 Rio okta kusuma
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files, to deal in the Software
 * without restriction, including without limitation the rights to use, copy,
 * modify, merge, publish, distribute, sublicense, and/or sell copies of the
 * Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "web_job.h"
#include "display_mode.h"
#include "netstack.h"
#include "string.h"
#include "timer.h"
#include "tls.h"

/* The kernel side of the Browser: a web::Transport over the TCP/TLS stack and the job that runs web::fetch() at the shell's idle point
   (see web_job.h). The engine itself (gui/web) knows nothing about sockets. */

namespace web
{
namespace
{
enum
{
    MAX_BODY = 2 << 20,
    MAX_REDIRECTS = 8,
    IDLE_MS = 15000,
    TOTAL_MS = 90000,
    CONNECT_MS = 6000,
    DNS_MS = 4000
};

struct Job
{
    volatile int state;
    volatile int cancel;
    volatile int abandon;
    volatile int phase;
    volatile long long bytes;
    char url[URL_MAX];
    FetchResult result;
    int sock;
    int tls;
};
Job g;

void set_msg(char* msg, int cap, const char* text)
{
    int i = 0;
    for (; text[i] && i < cap - 1; ++i) msg[i] = text[i];
    msg[i] = 0;
}

void drop_connection()
{
    if (g.sock < 0) return;
    if (g.tls) tls_close();
    net_tcp_close(0, g.sock);
    g.sock = -1;
    g.tls = 0;
}

int t_connect(void*, const char* host, int port, int tls, int ipv6, char* msg, int msg_cap)
{
    drop_connection();
    if (!net_ready())
    {
        set_msg(msg, msg_cap, "jaringan belum siap (jalankan dhcp)");
        return E_NONET;
    }
    if (g.cancel) return E_CANCEL;
    uint8_t a6[16];
    uint32_t ip = 0;
    if (ipv6)
    {
        if (net_ip6_parse(host, a6) != 0)
        {
            set_msg(msg, msg_cap, "alamat IPv6 tidak valid");
            return E_URL;
        }
    }
    else if (!net_parse_ipv4(host, &ip))
    {
        g.phase = PH_RESOLVE;
        if (net_dns_resolve(host, &ip, DNS_MS) != 0)
        {
            set_msg(msg, msg_cap, "nama tidak ditemukan");
            return E_RESOLVE;
        }
        if (g.cancel) return E_CANCEL;
    }
    g.phase = PH_CONNECT;
    int sk = net_tcp_socket(0);
    if (sk < 0)
    {
        set_msg(msg, msg_cap, "tidak ada soket bebas");
        return E_CONNECT;
    }
    int rc = ipv6 ? net_tcp6_connect(0, sk, a6, (uint16_t)port, CONNECT_MS) : net_tcp_connect(0, sk, ip, (uint16_t)port, CONNECT_MS);
    if (rc != 0)
    {
        net_tcp_close(0, sk);
        set_msg(msg, msg_cap, rc == -110 ? "server tidak menjawab" : "koneksi ditolak");
        return E_CONNECT;
    }
    g.sock = sk;
    if (tls)
    {
        if (g.cancel)
        {
            drop_connection();
            return E_CANCEL;
        }
        g.phase = PH_TLS;
        tls_set_verify(1);
        tls_set_extra_ca("");
        if (tls_connect(sk, host) != 0)
        {
            const char* e = tls_last_error();
            set_msg(msg, msg_cap, e && e[0] ? e : "jabat tangan TLS gagal");
            net_tcp_close(0, sk);
            g.sock = -1;
            return E_TLS;
        }
        g.tls = 1;
    }
    return E_OK;
}

int t_send(void*, const uint8_t* data, int n)
{
    if (g.sock < 0) return -1;
    int done = 0;
    g.phase = PH_SEND;
    while (done < n)
    {
        int part = n - done;
        if (part > (int)NET_TCP_MAX_IO) part = (int)NET_TCP_MAX_IO;
        int rc = g.tls ? tls_send(data + done, (uint32_t)part) : net_tcp_send(0, g.sock, data + done, (uint32_t)part, 4000U);
        if (rc <= 0) return rc < 0 ? rc : -1;
        done += rc;
    }
    return done;
}

int t_recv(void*, uint8_t* buf, int cap, int timeout_ms)
{
    if (g.sock < 0) return -1;
    if (cap > (int)NET_TCP_MAX_IO) cap = (int)NET_TCP_MAX_IO;
    if (timeout_ms > (int)NET_TCP_MAX_TIMEOUT_MS) timeout_ms = (int)NET_TCP_MAX_TIMEOUT_MS;
    if (timeout_ms < 1) timeout_ms = 1;
    int rc = g.tls ? tls_recv(buf, (uint32_t)cap, (uint32_t)timeout_ms) : net_tcp_recv(0, g.sock, buf, (uint32_t)cap, (uint32_t)timeout_ms);
    if (rc == -110) return RECV_TIMEOUT;
    return rc;
}

void t_close(void*) { drop_connection(); }
int t_cancelled(void*) { return g.cancel; }
uint32_t t_now(void*) { return (uint32_t)timer_millis(); }

void t_progress(void*, int phase, long long bytes)
{
    g.phase = phase;
    g.bytes = bytes;
}

void job_release_now()
{
    fetch_result_free(&g.result);
    g.result = FetchResult();
    g.state = JOB_IDLE;
}

/* runs at the shell's idle point, outside any GUI frame (display_run_deferred) */
void job_run()
{
    if (g.state != JOB_QUEUED) return;                      /* cancelled before it started, or already run */
    g.state = JOB_RUNNING;
    g.phase = PH_IDLE;
    g.bytes = 0;
    g.sock = -1;
    g.tls = 0;
    Transport t;
    t.ctx = 0;
    t.connect = t_connect;
    t.send = t_send;
    t.recv = t_recv;
    t.close = t_close;
    t.cancelled = t_cancelled;
    t.now = t_now;
    t.progress = t_progress;
    FetchLimits lim;
    lim.max_body = MAX_BODY;
    lim.max_redirects = MAX_REDIRECTS;
    lim.idle_ms = IDLE_MS;
    lim.total_ms = TOTAL_MS;
    fetch(g.url, &t, &lim, &g.result);
    drop_connection();
    if (g.abandon) job_release_now();
    else g.state = JOB_DONE;
}
}   // namespace

int job_start(const char* url)
{
    if (g.state != JOB_IDLE) return -1;
    int n = 0;
    while (url[n] && n < URL_MAX - 1)
    {
        g.url[n] = url[n];
        ++n;
    }
    g.url[n] = 0;
    g.cancel = 0;
    g.abandon = 0;
    g.phase = PH_IDLE;
    g.bytes = 0;
    g.sock = -1;
    g.state = JOB_QUEUED;
    if (display_defer(job_run) != 0)
    {
        g.state = JOB_IDLE;
        return -2;
    }
    return 0;
}

void job_cancel()
{
    if (g.state == JOB_QUEUED) g.state = JOB_IDLE;
    else if (g.state == JOB_RUNNING) g.cancel = 1;
}

int job_state() { return g.state; }

void job_progress(int* phase, long long* bytes)
{
    *phase = g.phase;
    *bytes = g.bytes;
}

const FetchResult* job_result() { return g.state == JOB_DONE ? &g.result : 0; }

void job_release()
{
    if (g.state == JOB_DONE) job_release_now();
}

void job_abandon()
{
    if (g.state == JOB_QUEUED) g.state = JOB_IDLE;
    else if (g.state == JOB_RUNNING)
    {
        g.cancel = 1;
        g.abandon = 1;
    }
    else if (g.state == JOB_DONE) job_release_now();
}

int job_net_ready() { return net_ready(); }

}   // namespace web
