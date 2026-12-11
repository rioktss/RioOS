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

#ifndef RIOOS_WEB_JOB_H
#define RIOOS_WEB_JOB_H

#include "web.h"

/*
 * One page fetch of the Browser app, run by the kernel but never inside a GUI frame.
 *
 * Fetching blocks: DNS, TCP and TLS wait for the network, and the network code pumps the GUI while it waits (net_poll_once ->
 * display_idle). A fetch started from inside a GUI frame would therefore run a GUI frame inside a GUI frame. So job_start() only
 * queues the work with display_defer(); the shell runs it at its prompt (display_run_deferred) and the GUI keeps drawing, from the
 * pump, while it works. The app watches job_state() from its tick.
 *
 *   IDLE -> QUEUED -> RUNNING -> DONE -> (job_release) -> IDLE
 *
 * job_cancel() on a queued job drops it, on a running one the fetch stops within a quarter of a second and ends in DONE with
 * E_CANCEL. job_abandon() is for the GUI shutting down: whatever happens, nobody has to read the result.
 */
namespace web {

enum { JOB_IDLE = 0, JOB_QUEUED = 1, JOB_RUNNING = 2, JOB_DONE = 3 };

int job_start(const char* url);              /* 0, or -1 when a job is still busy (retry later), -2 when it could not be queued */
void job_cancel();
int job_state();
void job_progress(int* phase, long long* bytes);
const FetchResult* job_result();             /* in JOB_DONE only, until job_release() */
void job_release();
void job_abandon();
int job_net_ready();                         /* the network is up */

}   // namespace web

#endif
