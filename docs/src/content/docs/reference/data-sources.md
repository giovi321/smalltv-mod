---
title: Data sources
description: "Where each ticker gets its prices: Yahoo Finance, cash.ch, GitHub, or your own webhook."
---

The ticker has four price sources:

- Yahoo Finance works out of the box with no server
- cash.ch covers Swiss instruments Yahoo does not carry, also with no server
- GitHub is a serverless proxy for cash.ch that you host yourself from a fork, so nothing runs on your own hardware
- A custom webhook lets you run your own source

Every ticker has its own source in the **Ticker** tab, so one rotation can mix all four.

## Yahoo Finance, the default

The device fetches Yahoo's public chart endpoint directly over HTTPS, one request per symbol:

```
GET https://query1.finance.yahoo.com/v8/finance/chart/AAPL?range=1d&interval=5m
```

It parses the price, the previous close (for the change and percent change), the currency and the sparkline. Any Yahoo symbol works: US and global stocks and ETFs, Swiss and European stocks (the `.SW` and `.DE` suffixes), crypto (`BTC-USD`) and FX (`EURUSD=X`).

The chart timeframe (`1d`, `5d`, `1mo`, `3mo`, `6mo`, `ytd`, `1y`, `2y`, `5y`, `max`) sets the candle interval automatically.

It needs no API key, account or backend, only outbound HTTPS. The device uses a bounded TLS buffer, because Yahoo's records are small. Yahoo's endpoint is unofficial and rate-limited, so do not set a very short refresh interval. The default 120 seconds is enough for 8 symbols.

## cash.ch, for Swiss instruments

Yahoo does not list many Swiss products: structured products, AMCs, tracker certificates and anything quoted off-exchange. The Swiss finance portal [cash.ch](https://www.cash.ch) does. The device queries cash.ch's public GraphQL endpoint directly over HTTPS with one small request per symbol, which returns the quote (price and day change) and a short series of daily closes for the sparkline. No API key or account is needed.

With this source the `symbol` field is a cash.ch listing key in the form `valor-marketId-currencyId`, for example `123456789-246-333`, not a ticker. The web UI's **cash.ch symbol finder** (Ticker tab) turns a pasted cash.ch link, ISIN, valor or instrument name into a key: it queries cash.ch's search from your browser, and one click adds the result as a ticker. To find a key by hand, open the instrument's page on cash.ch, open the browser dev tools' Network tab filtered to `graphql`, reload, and read the key from `variables.id` or `listingKeys` of any chart request.

Notes:

- The change fields are the change against the previous close, as with Yahoo
- The sparkline uses daily closes. cash.ch keeps roughly the last 6 months, so `6mo` is the longest timeframe with full data. Sub-daily timeframes add nothing for instruments that fix once a day
- Prices are what cash.ch shows: delayed or fixing prices depending on the venue
- The endpoint is unofficial and unauthenticated, and it can change or disappear without notice. For instruments that fix once a day, a poll every few minutes is more than enough

### cash.ch on the ESP8266

cash.ch's CDN requires a modern TLS handshake (ECDHE). The ESP32 boards handle it easily. The ESP8266 can do it too, but its memory is tight for the handshake, so the firmware adapts the cash.ch path:

- only cash.ch and Yahoo are offered ECDHE, which both require (the GitHub source stays on the older, cheaper handshake)
- the connection uses small buffers and resumes the TLS session, so only the first fetch per session is expensive
- a fetch is skipped when the heap is briefly too fragmented, and retried a few seconds later

None of this is visible in normal use: the prices show and update as usual.

For a device that never attempts the handshake, the **GitHub** source below is a drop-in alternative for the same listing keys. It is also the fix when cash.ch tickers on an ESP8266 stop fetching after night mode is turned on, see [Troubleshooting](/smalltv-mod/manual/troubleshooting/#a-ticker-stopped-working-after-i-turned-on-night-mode).

## Custom webhook

To control the data yourself (other providers, caching, secrets), set a ticker's source to **Webhook**. The device calls your URL, one request per symbol:

```
GET <webhookUrl>?symbol=AAPL&range=1d&points=48
```

and expects a small JSON object back:

```json
{
  "symbol": "AAPL",
  "name": "Apple",
  "price": 234.56,
  "currency": "$",
  "change": 2.34,
  "changePct": 1.01,
  "spark": [230.1, 231.0, 229.8, 234.56],
  "range": "1D",
  "ok": true
}
```

Only `price` is required. The full field table and two ready-to-import n8n workflows (Yahoo-only, and Yahoo + cash.ch in one) are in the repo under [`n8n/`](https://github.com/giovi321/smalltv-mod/tree/main/n8n).

The device pulls the data, so your backend never needs to know the device's IP, and it keeps working if that IP changes. Each ticker has its own source, so webhook tickers can share a rotation with Yahoo and cash.ch ones.

## GitHub

The **GitHub** source is a serverless proxy for cash.ch. A scheduled GitHub Action fetches cash.ch and publishes one small JSON file per listing key to a `data` branch. The device reads it from `raw.githubusercontent.com`, which every board can reach over plain static-RSA HTTPS (the same handshake GitHub self-update uses). The device does no ECDHE handshake, so it avoids the memory limits of the direct cash.ch path.

This repo does **not** run that publishing workflow. It ships the pieces as an example you set up in your own fork:

- [`.github/scripts/fetch-quotes.mjs`](https://github.com/giovi321/smalltv-mod/blob/main/.github/scripts/fetch-quotes.mjs): the fetcher. It needs only Node 20+, reads the config, and writes `out/quotes/<key>.json` in the exact JSON the firmware's webhook parser accepts
- [`quotes-config.json`](https://github.com/giovi321/smalltv-mod/blob/main/quotes-config.json): the symbol list, with a placeholder entry showing the format

To run it yourself, fork the repo, list your listing keys in `quotes-config.json`, and add a workflow like this as `.github/workflows/quotes.yml` in the fork:

```yaml
name: quotes

on:
  schedule:
    - cron: '2,17,32,47 * * * *'   # ~every 15 min, off the top of the hour
  workflow_dispatch:

concurrency:
  group: quotes
  cancel-in-progress: true

permissions:
  contents: write

jobs:
  publish:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4          # for quotes-config.json + the script
      - uses: actions/setup-node@v4
        with:
          node-version: '20'

      - name: Fetch quotes
        env:
          RUN_STAMP: ${{ github.run_id }}
        run: node .github/scripts/fetch-quotes.mjs

      # Publish as a single-commit orphan 'data' branch (force-pushed each run),
      # so the JSON never accumulates history in the repo.
      - name: Publish to data branch
        run: |
          cd out
          git init -q
          git checkout -q -b data
          git add quotes
          git -c user.name='quotes-bot' -c user.email='quotes-bot@users.noreply.github.com' \
              commit -q -m "quotes ${GITHUB_RUN_ID}"
          git push -f "https://x-access-token:${GH_TOKEN}@github.com/${GITHUB_REPOSITORY}.git" data
        env:
          GH_TOKEN: ${{ secrets.GITHUB_TOKEN }}
```

Committing on every run also keeps the schedule alive, because GitHub disables scheduled workflows after 60 days without repo activity. The workflow is free, because GitHub Actions has no minute limit on public repositories.

Then point the firmware at the fork by setting `REPO_OWNER`/`REPO_NAME` in `src/config.h` (they build the `raw.githubusercontent.com/<owner>/<repo>/data/quotes/` base URL) and flash it. Use it like the cash.ch source: set a ticker's source to **GitHub** and its symbol to the cash.ch listing key. A key works only once it is published, so let the workflow run once (or trigger it by hand) after adding a key.

This is the fallback option. On the ESP32 boards the direct cash.ch source is simpler and needs no published file. On the ESP8266 the direct source works too, and GitHub is there if you want the device never to do the ECDHE handshake.

## TLS on the ESP8266

HTTPS is RAM-tight on the ESP8266. It works, and the firmware tunes each source to fit (see the cash.ch notes above). The ESP32 boards have more headroom and need none of that tuning. For a webhook on your own LAN, plain HTTP avoids the TLS cost and is the most reliable option if you see instability.
