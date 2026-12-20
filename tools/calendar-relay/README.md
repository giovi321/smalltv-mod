# Calendar relay

Ready-made relays that fetch a calendar's iCalendar feed over HTTPS and serve
it to an ESP8266 SmallTV over plain HTTP, for the calendar screen.

An ESP8266 cannot read a feed over HTTPS: a feed comes in 16 KB TLS records
(Google and iCloud do not agree to smaller ones), and the record buffer plus
the handshake do not fit in its memory. The ESP32 boards read the feed
directly and need none of this.

The relay also keeps the feed's secret address off the device: the SmallTV only
knows the relay's address.

- `nginx.conf`: nginx location block
- `apache.conf`: Apache httpd 2.4 proxy rules
- `worker.js`: Cloudflare Worker for a workers.dev address
- `home-assistant.yaml`: Downloader automation for Home Assistant

The nginx and Apache relays check the calendar server's certificate (the
CA bundle path in them is Debian's and Ubuntu's: adjust it on other systems);
the Worker and Home Assistant do by default. The relay passes the feed
through unchanged. Setup steps for each:
https://giovi321.github.io/smalltv-mod/features/calendar/#esp8266-https-feeds-and-the-relay
