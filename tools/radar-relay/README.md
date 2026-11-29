# Plane radar relay

Ready-made relays that fetch adsb.fi over HTTPS and serve it to an ESP8266
SmallTV over plain HTTP, for the radar's Custom webhook source (#140).

- `n8n-smalltv-radar.json`: n8n workflow to import
- `home-assistant.yaml`: shell_command and automation for Home Assistant
- `nginx.conf`: nginx location block
- `apache.conf`: Apache httpd 2.4 rewrite and proxy rules
- `worker.js`: Cloudflare Worker for a workers.dev address

Setup steps for each: https://giovi321.github.io/smalltv-mod/features/radar-relay/
