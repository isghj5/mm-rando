# SearXNG Search Server — LLM Integration Guide

## Overview

This is a local SearXNG metasearch server running at `http://x570-ultra:8888`. It aggregates results from multiple search engines (Google, DuckDuckGo, Bing, Wikipedia, etc.) and returns them in a unified format.

## Quick Start

### Basic Search (JSON)

```
POST http://x570-ultra:8888/search
Content-Type: application/x-www-form-urlencoded

q=your+search+query&format=json
```

Example:
```
curl -X POST "http://x570-ultra:8888/search" -d "q=token1+token2&format=json"
```

## Request Parameters

| Param | Required | Description |
|-------|----------|-------------|
| `q` | Yes | Search query (URL-encoded) |
| `format` | No | Output format: `json` (default: `html`) |
| `categories` | No | Comma-separated categories (see below) |
| `language` | No | Language code, e.g. `en`, `de`, `all` |
| `time_range` | No | `day`, `week`, `month`, `year` |
| `safesearch` | No | `0` (off), `1` (moderate), `2` (strict) |
| `pageno` | No | Page number (1-based, default: 1) |

### Available Categories

`general`, `news`, `images`, `videos`, `science`, `files`, `it`, `music`, `map`, `social media`, `shopping`, `dictionaries`, `define`, `currency`, `weather`, `blogs`, `q&a`, `apps`, `books`, `radio`, `lyrics`, `movies`, `translate`, `icons`, `packages`, `software wikis`, `scientific publications`, `web`, `repos`, `wikimedia`, `other`, `cargo`

## Response Format (JSON)

```json
{
  "query": "original query",
  "results": [
    {
      "title": "Result Title",
      "url": "https://example.com/page",
      "content": "Snippet or description text",
      "engine": "bing news",
      "engines": ["google", "bing", "duckduckgo"],
      "score": 12.0,
      "category": "news",
      "publishedDate": "2026-06-22 09:24:49",
      "metadata": "2 hours ago | CNN on MSN",
      "source": "CNN",
      "thumbnail": "https://...",
      "parsed_url": ["https", "example.com", "/path", "", "", ""]
    }
  ],
  "number_of_results": 1234,
  "unresponsive_engines": [["engine_name", "reason"]]
}
```

> **`number_of_results` may be `null`** even when results are present (engines like google cse don't report totals). Always count the `results` array instead.

### Result Fields

| Field | Description |
|-------|-------------|
| `title` | Page title |
| `url` | Direct link to the result |
| `content` | Text snippet/description from the page |
| `engine` | Which engine provided this specific result (singular source) |
| `engines` | All engines that returned this result — use this to cross-verify credibility; more engines = higher confidence |
| `score` | Relevance score (higher = more relevant) |
| `category` | Result category |
| `publishedDate` | Publication date in ISO format if available (may be `null`) |
| `pubdate` | Alternative date field (format varies by engine) |
| `metadata` | Relative recency and source (e.g. "2 hours ago | CNN") — most reliable indicator of freshness |
| `source` | Source name (e.g. "CNN", "Wikipedia") |
| `thumbnail` | Thumbnail URL (for images/videos) |
| `parsed_url` | URL components: [scheme, host, path, params, query, fragment] |

## Fetching Result Pages

To read the full text of a result (not just the snippet):

- **Preferred: use the `read` tool directly on the URL.** It fetches the page and extracts clean text/markdown (append `:raw` for the raw HTML). Most reliable path — dodges the parsing/bot problems below. *Verified 2026-10-07: pulled the full The Verge article where `curl | grep` returned nothing.*
- **Don't parse HTML with a naive `grep '<p>'`.** Site content usually lives in `<div>`/`<article>`, and the *first* `<p>` lines are nav/byline/sidebar widgets, not the story (e.g. KitGuru, eCoustics). If you must grep, target the `<article>` block and strip tags — or just use `read`.
- **Skip aggregator mirrors like `msn.com`.** Results whose `url` is an `msn.com` mirror are JS/bot-walled and return empty via curl. Fetch the original source domain instead (`theverge.com`, `tweaktown.com`, `kitguru.net`).
- **Some sites block non-browser fetchers with 403** (e.g. `strategywiki.org`). Retry with `curl` and a browser User-Agent:
  ```bash
  curl -s -A "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0 Safari/537.36" \
      "https://example.com/page"
  ```
- **`web_search` / `WebFetch` (harness tools) are unreliable from this box** — datacenter/shared-egress IPs get Cloudflare/bot-challenged (all providers failed 2026-10-07). The local SearXNG above is the reliable search path; use `read` for fetching.
- Verify important claims against the fetched page text, not the search snippet.

## Best Practices

### 1. Always use POST, not GET

The server is configured for POST requests. GET requests will be rejected.

### 2. Use JSON format

Always set `format=json` for programmatic consumption. HTML output is for browsers.

### 3. Filter by category when possible

If you need news, use `categories=news`. If you need general web results, use `categories=general` or omit it entirely.

### 4. Handle errors gracefully

- **403 Forbidden** — format not enabled (unlikely if `json` is in formats) or no query provided
- **400 Bad Request** — missing `q` parameter
- **Empty results** — some engines may be temporarily suspended after errors. The server automatically backs off and retries later. Check `unresponsive_engines` in the response to diagnose.
- **Rate-limited engines** — if `unresponsive_engines` lists multiple major engines (e.g., brave, duckduckgo, startpage) with reasons like "too many requests", "CAPTCHA", or "Suspended", stop issuing further search queries immediately. Each additional query extends the suspension. See Best Practice #7 for the response protocol.

### 5. Understand engine behavior

- **`engine` vs `engines`**: `engine` is the single engine that provided the result; `engines` is a list of all engines that returned it. Results appearing across multiple engines (e.g., `["google news", "bing news", "duckduckgo news"]`) are higher-confidence.
- **Engine suspension**: Engines can be temporarily suspended. Common causes:
  - CAPTCHA returned → suspended for 1 hour
  - 429 (Too Many Requests) → suspended for 3 minutes
  - General errors → 5-second pause (grows up to 120 seconds)
- **`unresponsive_engines`**: The response includes this array listing suspended engines. If your search returns few or no results, check this field — retry after a brief wait.
- **Note (observed 2026-10-07):** the *news*-category engines (`brave.news`, `google news`, `reuters`) are often suspended simultaneously, but `general`/`it`/`web` categories and the `duckduckgo`/`bing` results are unaffected — `categories=news` still returns plenty. A few down news engines is not a failed search.

### 6. Use `site:` for source filtering

The `site:` operator works to restrict results to a specific domain:
```
POST /search?q=site:reuters.com+election+results&format=json&categories=news
```
Supported in both `general` and `news` categories.

**Important:** If the domain doesn't exist or was never indexed, search engines return zero results silently — no error, no warning. Verify the domain is real before using `site:` (e.g., try fetching it with `WebFetch` first). A zero-result `site:` query is not evidence of rate-limiting.

### 7. Respect rate limits — STOP when engines are suspended

**Issue queries sequentially, never in parallel.** Humans don't fire multiple search queries simultaneously — doing so is a primary signal for bot detection. Wait at least 1-2 seconds between requests, and always wait for one search to complete before issuing the next.

Do not rapid-fire queries.

**When you detect rate-limited engines in `unresponsive_engines`:**

1. **Stop immediately** — do NOT retry or issue new search queries. Each additional query signals bot-like behavior and extends the suspension. Common suspension triggers:
   - "too many requests" (429) → suspended for 3 minutes, grows with repeated offenses
   - "CAPTCHA" → suspended for 1 hour
   - "unexpected crash" → may indicate rate-limit-induced failures

2. **Assess the situation:**
   - If 1-2 engines are suspended but others returned results → the results you have are sufficient, stop searching
   - If all major engines are suspended and you got zero results → abandon the search, tell the user the engines are rate-limited, and suggest alternatives below

3. **Alternative approaches when rate-limited:**
   - Use the `WebFetch` tool to directly fetch known URLs (e.g., wiki pages, documentation sites, GitHub repos)
   - Search local files or documentation already available on the system
   - Ask the user if they can provide specific URLs or documentation to review
   - **Tell the user the SearXNG instance is rate-limited** — the user may be able to search in their own web browser, which won't share the same rate-limit counters
   - Wait until the suspension period expires before attempting new searches (minimum 3 minutes for 429, 1 hour for CAPTCHA)

4. **Never** keep querying in a loop hoping engines will recover — this makes the problem worse.

### 8. Pagination

For large result sets, use `pageno=2`, `pageno=3`, etc. Most engines support up to ~10 pages.

### 9. Checking result freshness

For time-sensitive queries, rely on the `metadata` field (e.g., "2 hours ago | CNN") rather than `publishedDate`, which may be `null` or inconsistent across engines. Alternatively, use `time_range=day` or `time_range=week` to filter by recency.

## Examples

### General web search
```
POST /search?q=python+web+frameworks&format=json&categories=general
```

### News search (last week)
```
POST /search?q=election+results&format=json&categories=news&time_range=week
```

### Science search
```
POST /search?q=quantum+computing&format=json&categories=science
```

### Image search
```
POST /search?q=sunset&format=json&categories=images
```

### Search in a specific language
```
POST /search?q=recetas+de+cocina&format=json&language=es
```

## Configuration

The server configuration is at `/etc/searxng/settings.yml`. Key settings:

- `formats` — enabled output formats (must include `json`)
- `server.secret_key` — Flask signing key (change from default)
- `outgoing.request_timeout` — timeout per engine request (default: 3s)
- `outgoing.pool_maxsize` — max concurrent connections (default: 20)
- `search.safe_search` — content filter level (0=off, 1=moderate, 2=strict)

## Available Engines

The server has 170+ engines configured. Active engines include: Google, DuckDuckGo, Bing, Wikipedia, Wikidata, Brave, Startpage, YouTube, Reddit, GitHub, arXiv, and many more.

To see all available engines:
```
curl -s http://x570-ultra:8888/config | python3 -m json.tool
```
