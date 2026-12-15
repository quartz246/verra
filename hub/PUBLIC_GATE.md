# Making the live page public (NOT APPLIED - needs the owner's yes, through Fable)

No change to dashboard/server.py is needed. The Cloudflare tunnel for verra.example.com runs on the
workstation (127.0.0.1), config ~/.cloudflared/qnx.yml. One ingress rule, placed above the catch-all 8300 rule,
sends /verra/live/* straight to the hub (the hub already serves the page and API under /verra/live/):

```diff
 ingress:
   - hostname: verra.example.com
     path: ^/downbeat/qnx-live/
     service: http://127.0.0.1:8310
+  - hostname: verra.example.com
+    path: ^/verra/live(/|$)
+    service: http://127.0.0.1:9300
   - hostname: verra.example.com
     service: http://127.0.0.1:8300
   - service: http_status:404
```
then restart that cloudflared (by PID) so it rereads the config.

The hub that serves the public must run with the proxy trusted, so visitor IPs come from CF-Connecting-IP
(otherwise every visitor would share one rate-limit bucket and be treated as local = operator):
```sh
python3 -I hub/hub.py --bind 127.0.0.1 --http-port 9300 --udp-port 9310 --cmd 127.0.0.1:9311 \
    --world-ctl 127.0.0.1:9321 --trusted-proxies 127.0.0.1 --label hero
```
Port 9300 = integration hub (Fable's); swap to whichever hub is live. Host allowlist already contains
verra.example.com and the Origin allowlist https://verra.example.com.
Optional (server.py's site, not mine): a "Watch it live" link on /verra/ pointing to /verra/live/.
