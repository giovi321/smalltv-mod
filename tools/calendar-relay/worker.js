// SmallTV calendar relay, as a Cloudflare Worker.
//
// An ESP8266 SmallTV cannot read a calendar feed over HTTPS (its TLS record
// buffer would not fit in memory). This Worker fetches the feed over HTTPS and
// hands it to the device over plain HTTP. Deploy it on a workers.dev address,
// add the secrets below (Settings > Variables and Secrets), and set the
// calendar address on the SmallTV to:
//
//   http://<worker-name>.<your-subdomain>.workers.dev/?key=<KEY>
//
// Secrets:
//   FEED  your calendar's secret iCal address (https:// or webcal://)
//   KEY   a long random value; requests without it get a 403. The feed is
//         read-only access to your calendar: keep KEY as secret as FEED.
//
// The Worker follows redirects (iCloud moves calendars between its servers).
// Note: plain-HTTP requests travel the internet in clear text, KEY included.
// If that matters, run one of the LAN relays (nginx, Apache, Home Assistant).

export default {
  async fetch(request, env) {
    const q = new URL(request.url).searchParams;
    if (!env.KEY || q.get("key") !== env.KEY) return new Response("wrong or missing key\n", { status: 403 });
    if (!env.FEED) return new Response("set the FEED secret\n", { status: 500 });

    const feed = env.FEED.replace(/^webcal:\/\//i, "https://");
    let upstream;
    try {
      upstream = await fetch(feed, {
        headers: { accept: "text/calendar", "user-agent": "smalltv-calendar-relay" },
        redirect: "follow",
        // Several SmallTVs on one calendar share one upstream request.
        cf: { cacheTtl: 300, cacheEverything: true },
      });
    } catch (e) {
      return new Response("feed unreachable\n", { status: 502 });
    }
    if (!upstream.ok) return new Response("feed answered " + upstream.status + "\n", { status: 502 });

    return new Response(upstream.body, {
      status: 200,
      headers: { "content-type": "text/calendar; charset=utf-8", "cache-control": "no-store" },
    });
  },
};
