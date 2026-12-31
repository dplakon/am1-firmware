# Network call review · U1 excerpt

Copied from PR #38, `codex/network-call-review` at `df75ec8`. The following is the proposed verification plan, not a record of completed measurements.

## Verification plan and on-call diagnostics

Proposed gates, **unproven on hardware**. Implement in order, one independently tested change at a time. Resolve the relevant stories before changing behavior or contracts. Keep each step's measurements in the following steps.

**Every unit** emits bounded structured Serial records at decision, start and finish of each applicable step, including cancellation, failure and cleanup. Include monotonic time, boot-local operation ID, parent sync ID, unit, route template, step, phase, attempt, owner, idle duration, status, sent/received bytes, elapsed time, retry delay, error ID, ESP/TLS/I/O codes, free internal bytes and largest internal block. Use both heap functions from DeviceTransport.h:115–121 with INTERNAL and 8BIT together. Sample before and after **every** network operation, including radio, lookup, TLS, write, read and close, and around SD commit, signature verification and writer allocation/release. Aggregate repeated nonblocking polls into step minima and counts. Capture before formatting, use bounded storage, count dropped records. Instrument SDK events or correlate a bench trace for autonomous SNTP and DHCP. Never log credentials, link codes, raw URLs with keys, audio, names or response bodies.

Example synthetic record, values illustrative only:

```json
{"ms":12921,"op":42,"parent":40,"unit":"U1","route":"groups/next","step":"tls","phase":"end","attempt":1,"owner":"group","idle_ms":12000,"status":0,"sent":0,"received":0,"elapsed_ms":124,"retry_ms":15000,"error_id":"U1.group_next.tls.alloc","esp":0,"tls":0,"io":0,"free_internal":62000,"largest_internal":39000}
```

Use stable IDs `unit.route.step.reason`. The table gives additional distinct reason suffixes. For every route separately distinguish wifi_lost, clock_invalid, dns_timeout, dns_empty, tcp_refused, tls_init, tls_certificate, tls_handshake, alloc, write_failed, read_failed, stalled, deadline, http_401, http_404, http_409, http_429, each other HTTP status by number, bad_headers, oversize, invalid_body, storage_full, short_write, readback_failed and close_failed. Preserve native reason codes for unexpected errors. Normal user preemption is a cancellation event. Test each injected fault against its own ID and cleanup, never collapse all failures into “network error”.

| Unit | Steps to trace | Pass or fail, with distinct failure suffixes |
|---|---|---|
| U1 Measure unchanged firmware | radio → DNS → TLS → request → response → close | Script all 17 routes, inject failures and reconcile attempts with AP capture and HTTP logs. Fail on missing pair (missing_span), wrong count (count_mismatch), lost log (log_drop) or secret (redaction). |
