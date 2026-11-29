// SmallTV plane radar relay, as a Cloudflare Worker.
//
// The ESP8266 SmallTV cannot read adsb.fi or adsb.lol over HTTPS any more
// (#140). This Worker fetches the feed over HTTPS and hands it to the device
// over plain HTTP. Deploy it on a workers.dev address, then set the radar
// source to Custom webhook with:
//
//   http://<worker-name>.<your-subdomain>.workers.dev/
//
// The device appends ?lat=<lat>&lon=<lon>&dist=<km> to that URL.
//
// Optional: set a secret named KEY (Settings > Variables and Secrets) and add
// ?key=<the same value> to the webhook URL. Requests without it get a 403, so
// nobody else can use your Worker's free request quota.
//
// Optional: set a variable named FEED to "adsblol" to use adsb.lol instead of
// adsb.fi.

const FEEDS = {
  adsbfi: "https://opendata.adsb.fi/api/v3/lat/{lat}/lon/{lon}/dist/{nm}",
  adsblol: "https://api.adsb.lol/v2/lat/{lat}/lon/{lon}/dist/{nm}",
};

function json(status, body) {
  return new Response(JSON.stringify(body), {
    status,
    headers: { "content-type": "application/json" },
  });
}

export default {
  async fetch(request, env) {
    const q = new URL(request.url).searchParams;

    if (env.KEY && q.get("key") !== env.KEY) return json(403, { error: "wrong or missing key" });

    const lat = Number(q.get("lat"));
    const lon = Number(q.get("lon"));
    const km = Number(q.get("dist"));
    if (!q.get("lat") || !q.get("lon") || !Number.isFinite(lat) || !Number.isFinite(lon) ||
        Math.abs(lat) > 90 || Math.abs(lon) > 180 || !(km > 0)) {
      return json(400, { error: "expected ?lat=<deg>&lon=<deg>&dist=<km>" });
    }
    // The feeds take nautical miles and cap the radius at 250 nm. The +1 makes
    // sure the edge of the ring is covered, the same as the device's own fetch.
    const nm = Math.min(250, Math.ceil(km / 1.852) + 1);

    const template = FEEDS[env.FEED] || FEEDS.adsbfi;
    const url = template
      .replace("{lat}", lat.toFixed(4))
      .replace("{lon}", lon.toFixed(4))
      .replace("{nm}", String(nm));

    let upstream;
    try {
      upstream = await fetch(url, {
        headers: { accept: "application/json", "user-agent": "smalltv-radar-relay" },
        // Several SmallTVs at the same place share one upstream request.
        cf: { cacheTtl: 5, cacheEverything: true },
      });
    } catch (e) {
      return json(502, { error: "feed unreachable" });
    }
    if (!upstream.ok) return json(502, { error: "feed answered " + upstream.status });

    return new Response(upstream.body, {
      status: 200,
      headers: { "content-type": "application/json", "cache-control": "no-store" },
    });
  },
};
