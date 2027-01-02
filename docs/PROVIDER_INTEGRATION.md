# Provider integration analysis

This document records how AI Usage Monitor obtains data for every provider, what is
actually available, and what is intentionally unavailable. No integration is simulated
and no browser cookies, password interception or token harvesting is used. The monitor
never calls an AI model to measure a quota and never generates paid model requests.

Status legend:

- **Verified live** — exercised against the real service/CLI on the development host.
- **Implemented, credential required** — official endpoint and parser implemented and
  unit-tested with fixtures; a live account credential was not available during
  verification.
- **Unavailable by design** — no public or authorized interface exists; the UI shows an
  explicit unavailable state and supports manual subscription entry.

| Provider | Auth methods | Usage / remaining | Reset | Subscription info | Cost / balance | Frequency / limits | Status |
|---|---|---|---|---|---|---|---|
| OpenCode Go | API key (`OPENCODE_GO_API_KEY`, key file, KWallet), OpenCode Console browser device sign-in, or existing CLI session (`opencode.db` / `auth.json`) | Rolling 5-hour, weekly and monthly % used + remaining | Yes (server `resetsAt`) | Price/billing not exposed by API; manual entry | Local token usage by model; subscription cost optional manual | Read-only `GET /zen/go/v1/usage` + `/models`; default 5 min poll, backoff on errors; app OAuth tokens refreshed with rotation under `opencode-auth.lock`; HTTPS or local/private LAN URLs only | **Verified live**; browser device sign-in and CLI fallback parser tested |
| OpenRouter | API key (management/owner key for account credits) | Key monthly/daily/weekly spend, key cap used/remaining, budgets | Key `limit_reset` when configured | Not exposed; manual entry | Account credits from `/api/v1/credits` (management key), key spend from `/api/v1/key` | Read-only GET; 5 min poll | **Implemented, credential required** (parser tested; missing key shown honestly) |
| Google AI Pro / Gemini | No public OAuth/usage API | Not available via API | No | Not exposed; manual | Prepay balance only in AI Studio | Do not poll; explicit unavailable state | **Unavailable by design** (verified no public API) |
| Google Antigravity | Existing Antigravity CLI login (`agy login`) | Shared 5-hour and weekly pools: Gemini models and Claude/GPT models | Yes (`reset_time`) | Plan name/status inferred from CLI; price/renewal not exposed → manual | No cost/balance in CLI | Runs `agy usage --json` (local CLI metadata, 0 model tokens), 5 min poll | **Verified live** |
| ChatGPT / Codex | In-app browser OAuth sign-in (PKCE, system browser) or existing Codex CLI OAuth session (`~/.codex/auth.json` / `CODEX_HOME`), safely shared with the CLI | 5-hour session + weekly windows, plan, credits, reset times; local Codex rollout token counts shown separately | Yes | Plan type and renewal from API when available; price manual | Credits balance and banked resets when reported | Usage `GET /backend-api/wham/usage`; refresh via official `/oauth/token` under `auth.lock`, atomic 0600 write preserving unknown fields; failed refresh never touches the CLI file | **Implemented + parser, refresh and lock tests; full sign-in needs your account** |
| Claude / Claude Code | Existing Claude Code OAuth session (`~/.claude/.credentials.json`), automatically refreshed via official `/v1/oauth/token` under a file lock with atomic writes | 5-hour, weekly, Opus/Sonnet weekly windows; local Claude Code log tokens | Yes | Plan type from credentials file; price/renewal manual | Extra usage credits limit if enabled | Usage `GET /api/oauth/usage`; expired OAuth refreshed; API key distinguished from expired OAuth; 403/429/5xx not reported as expiry | **Implemented + parser and refresh tests; requires login** |
| GitHub Copilot | Personal GitHub PAT with billing/Plan read permission (`GH_TOKEN` or key file) | Monthly AI credits and premium requests used; allowance maximum not returned by API | No reset time from API; monthly period shown | Plan price/renewal not exposed → manual | Net billed amount + list value; tokens per model | Read-only official billing API; 5 min poll (authenticated requests) | **Verified live** |
| DeepSeek API | API key (`DEEPSEEK_API_KEY`) | No subscription windows | No | Manual | Prepaid balance via `GET /user/balance` (CNY/USD, granted/topped-up) | Read-only GET; 5 min poll | **Implemented, credential required** |
| OpenAI API | Organization Admin API key (`OPENAI_ADMIN_KEY`) | No per-key usage endpoint; organization costs available | No | Manual | Organization daily cost buckets via `GET /v1/organization/costs` | Admin key required; regular API keys cannot read usage | **Implemented, credential required** (fixture tested) |
| Anthropic API | Organization Admin API key (`ANTHROPIC_ADMIN_KEY`) | Organization usage/cost reports; API keys cannot read them | No | Manual | Cost report via `GET /v1/organizations/cost_report` | Admin key required; 5 min poll | **Implemented, credential required** (fixture tested) |
| Hermes Agent | Local read-only Hermes SQLite databases (`~/.hermes/state.db`, `projects.db`, `kanban.db`) or remote read-only dashboard API with native PKCE browser sign-in | No subscription windows; local usage tokens or remote `/api/analytics/usage` totals/daily/by-model | Remote: `/api/status` and analytics period (30 days), no provider reset windows | Manual | Tokens, models, projects, active agents/tasks; cost when Hermes records non-zero billed cost | Local file reads (no network) or read-only `GET /api/analytics/usage?days=30` + `/api/status`; remote token set kept only in KWallet and refreshed via `/auth/native/refresh` | **Local verified live; remote parser/token flow tested, full login account-specific** |

## Detailed notes

### OpenCode Go

- Official usage endpoint: `GET https://opencode.ai/zen/go/v1/usage` with
  `Authorization: Bearer <token>`. Response: `usage.{rolling,weekly,monthly}` with
  `status`, `percent` (used 0–100) and `resetsAt`. The 5-hour window is the `rolling`
  window (20% of monthly allowance), weekly is 50% and monthly is the full allowance.
- Credential selection reads the live OpenCode v2 store
  `~/.local/share/opencode/opencode.db` (`credential` table, including both API-key and
  OAuth entries) first, then legacy `~/.local/share/opencode/auth.json` as fallback; a
  stale legacy key can never mask the current v2 credential. Existing CLI refresh
  tokens are never copied to app storage and CLI databases are never written.
- Settings also offers official OpenCode Console device sign-in (browser device code
  flow) and stores the resulting OAuth token set only in KWallet/Secret Service;
  expired app-managed OAuth tokens are refreshed automatically with rotation. Refresh
  takes `opencode-auth.lock`, re-reads the stored token under the lock (reusing a
  token already rotated by another process), writes the new token set atomically and
  removes the lock file while still holding it.
- Console and API URLs must be HTTPS, or HTTP only for localhost/private LAN hosts;
  URLs with embedded credentials are rejected and the server-provided verification URL
  must stay on the configured console origin.
- Available models: `GET https://opencode.ai/zen/go/v1/models` (`data[].id`).
- Local OpenCode statistics: read-only SQLite over
  `~/.local/share/opencode/opencode.db` (`session_v2` tokens, model, cost, timestamps).
  No write access and no token is taken from that database.
- Remaining values are derived as `100 - percent`; model list is informational.
- The monitor does not call any model endpoint to check a quota.

### OpenRouter

- `GET /api/v1/key`: key-scoped usage (`usage`, `usage_daily`, `usage_weekly`,
  `usage_monthly`), `limit`, `limit_remaining`, `limit_reset`, `budgets`.
- `GET /api/v1/credits`: account-wide `total_credits` and `total_usage`; requires a
  management/owner key. If a standard key receives 403/404, the app keeps the key
  data and shows "account balance unavailable (management key required)" rather than
  zero.
- Account balance is never conflated with per-key spending caps or user budgets.
- Every parse error is reported even when `/credits` returns 403, so a partial
  response never looks like a complete one.
- Per-model analytics via `/api/v1/analytics/*` requires a management key; not queried.

### Google AI Pro / Gemini API

- Google's Gemini API documentation states that usage/quota is visible in AI Studio
  and that there is no public API, OAuth scope or rate-limit header for aggregate
  usage/quota. Google AI Pro consumer allowances apply inside AI Studio/consumer apps
  and are not exposed through a public API.
- Google Antigravity is a separate product with its own shared model pools and is
  monitored separately via the Antigravity CLI. Its quotas are not equated with
  Gemini API or Google AI Pro limits.

### Google Antigravity

- Uses the already authenticated Antigravity CLI: `agy usage --json`. This is a local
  CLI command whose payload has `usage: {input_tokens: 0, output_tokens: 0}` — it does
  not consume model tokens.
- Parses `command.data.groups[].buckets[]`: group name, bucket window (`5h`, `weekly`),
  `remaining_fraction`, `reset_time`; falls back to the tab-separated `response` text
  for older CLI versions.
- Group descriptions list the models sharing each pool (Gemini Neon/Carbon/Helium/
  Hydrogen/Orchestrator; Claude Opus/Sonnet and GPT models). Limits are shown per
  shared pool, never reduced to one blended percentage.
- Plan price and renewal are not exposed by the CLI → manual subscription entry.

### ChatGPT / Codex

- Consumer ChatGPT/Codex plans are separate from OpenAI API billing. The app never
  presents ChatGPT subscription limits as OpenAI API limits.
- Reads an existing Codex CLI OAuth session from `~/.codex/auth.json` (or
  `$CODEX_HOME/auth.json`) or an in-app session stored in KWallet/Secret Service and
  calls the Codex usage endpoint used by the CLI
  (`https://chatgpt.com/backend-api/wham/usage`) read-only. Before expiry (5-minute
  window) and on HTTP 401 it refreshes via `https://auth.openai.com/oauth/token`
  (JSON body as used by the official CLI) under a shared `auth.lock` file lock for
  CLI sessions (or `codex-auth.lock` for the app session),
  re-reading the file inside the lock, preserving unknown fields and writing
  atomically with 0600 permissions. Rotating refresh tokens stay in place for CLI
  sessions. Permanent refresh rejection is reported as expired sign-in; 403, 429,
  5xx, network and malformed responses are not.
- In-app sign-in uses the official Codex OAuth PKCE flow: loopback callback on
  `127.0.0.1:1455` (fallback `1457`), a random state and S256 verifier, and the system
  default browser. No cookies or passwords are read, no tokens are logged, and no
  paid model requests are made to check limits.
- Windows: `primary_window` / `secondary_window` labelled by `limit_window_seconds`
  (18000 → 5-hour, 604800 → weekly), `used_percent`, `reset_at`; `additional_rate_limits`
  become separate limits; plan type, credits balance, banked reset count; other
  non-window API errors surface as degraded/unavailable rather than expiry.
- Optional local statistics parse `~/.codex/sessions/**/*.jsonl` (`token_count`
  events) and are marked as local/historical usage — never as subscription quota
  consumption; quota limits are shown only from the usage API.

### Claude / Claude Code

- Consumer Claude plans are separate from Anthropic API billing.
- Reads an existing Claude Code OAuth session from `~/.claude/.credentials.json`
  (`claudeAiOauth.accessToken`, `subscriptionType`, `expiresAt`) and calls
  `https://api.anthropic.com/api/oauth/usage` read-only (OAuth beta header,
  `User-Agent: claude-code/2.1.0`). Expired OAuth tokens are refreshed automatically
  via `https://platform.claude.com/v1/oauth/token` under a file lock with atomic
  writes that preserve unknown fields; rejected API keys are distinguished from
  expired OAuth, and 403/429/5xx/network errors are not treated as expiry.
- Parses `five_hour`, `seven_day`, `seven_day_opus`, `seven_day_sonnet` utilization
  and reset times, plus `extra_usage` monthly credits when enabled.
- Local usage stats from `~/.claude/projects/**/*.jsonl` are optional and marked
  local/medium confidence.

### GitHub Copilot

- Official GitHub REST billing endpoints for a personal plan:
  - `GET /users/{username}/settings/billing/ai_credit/usage`
  - fallback `GET /users/{username}/settings/billing/premium_request/usage`
- Returns usage items with `model`, `grossQuantity` (AI credits or premium requests),
  token counters (`tokenInput`, `tokenOutput`, `tokenCacheRead`, …), list value
  (`grossAmount`) and billed amount (`netAmount`).
- The allowance maximum and renewal date are not returned by this API; therefore the
  provider does not invent a percentage bar. It shows used AI credits and tokens, and
  a percentage bar appears only if the user defines a monthly budget or valid cap.
- Costs are reported as monthly totals only; today and week are marked unavailable
  instead of showing zero.

### DeepSeek API

- Official `GET https://api.deepseek.com/user/balance`: `is_available`,
  `balance_infos[]` with `currency` (CNY/USD), `total_balance`, `granted_balance`,
  `topped_up_balance`. Balance only; no quota windows or cost history.

### OpenAI API

- Official Admin API: `GET https://api.openai.com/v1/organization/costs` with an
  Admin API key (`sk-admin-…`), daily buckets for 31 days.
- Regular project keys receive a clear "Admin API key required" message; no usage is
  fabricated. No per-key remaining quota exists publicly.

### Anthropic API

- Official Admin API: `GET https://api.anthropic.com/v1/organizations/cost_report`
  (`anthropic-version: 2026-10-21`) with an Admin API key (`sk-ant-admin-…`),
  `bucket_width=1d`, 31 days. Cost data only for API organizations; no consumer plan
  limits.

### Hermes Agent

- Local mode (default) reads local Hermes databases
  read-only:
  - `state.db`: `session_model_usage` (tokens, requests, estimated/actual cost by model
    and billing provider), `sessions` (daily totals, project id, cwd, activity; daily
    costs use `actual_cost_usd` when greater than zero, otherwise
    `estimated_cost_usd`).
  - `projects.db`: project names for project breakdown.
  - `kanban.db`, or legacy `~/.hermes/kanban.db` and
    `~/.hermes/kanban/boards/*/kanban.db`: counts of active (`running`/`in_progress`)
    tasks only; task titles and bodies are never read.
  - Paths can be overridden per provider (`dbPath`, `projectsDb`, `kanbanDb`); setup
    detection and setup-info honour the configured database path.
- Remote mode (optional): set the server URL in Settings/Wizard. The app uses only
  read-only `GET /api/analytics/usage?days=30` and `GET /api/status`, authenticates with
  the official native PKCE flow (`/auth/native/authorize` → loopback callback →
  `/auth/native/token`) and refreshes via `/auth/native/refresh`. Access/refresh tokens
  are stored only in KWallet/Secret Service. No passwords or browser cookies are captured.
- No Hermes server address is embedded in the repository; local files remain the default.
- Plain `http://` is accepted only for localhost/private LAN (e.g. 192.168.x.x); public
  servers must use `https://`. No Hermes database is copied or exposed by this project.
- Hermes usage is never added on top of provider usage in the same total; each provider
  is displayed independently, so Hermes and OpenCode Go are not double counted.
- Cost is shown only when Hermes records a non-zero cost; otherwise the unavailable
  cost reason is shown.

## Request frequency and reliability

- Default refresh: 300 seconds (configurable globally and per provider, minimum 30s).
- On-demand refresh: user-triggered; limited to at most one request every 5 seconds
  per provider; concurrent fetches for the same provider are ignored.
- Failures: exponential backoff `max(30, interval) * 2^(failures-1)` capped at 1800
  seconds; treated as failures are error connections, degraded responses carrying an
  error, HTTP 403/429 rate-limit responses, unauthorized/expired/missing-key auth and
  unconfigured providers. A server `Retry-After` on 429/503 extends the wait when it
  is longer than the backoff; success resets the error count.
- Changing unrelated settings (theme, thresholds, exchange rates, budgets) or another
  provider's configuration keeps the existing schedule and error count for unchanged
  providers; changed provider configuration or refresh interval reschedules only that
  provider.
- Secrets and OAuth tokens are kept only in KWallet/Secret Service. OAuth refresh uses
  the official token endpoints under an inter-process lock (`auth.lock`/
  `codex-auth.lock` for Codex, `.credentials.json.lock` next to Claude credentials,
  `opencode-auth.lock` for OpenCode Go), re-reads credentials under the lock,
  preserves unknown fields and writes atomically with owner-only permissions (0600);
  failed refreshes leave existing credentials untouched.
- URLs used for API calls and OAuth flows must be HTTPS (HTTP only for
  localhost/private LAN), reject embedded userinfo, and server-provided verification
  URLs must share the configured console origin.
- Cached snapshots are shown immediately after startup; local file-based providers
  (Hermes, OpenCode local stats, Antigravity CLI, Codex/Claude local logs) do not
  generate API cost.
- Reset countdowns are rendered client-side from `resetsAt`; no API polling is needed
  between refreshes.
- The Plasma applet polls `aium-ctl applet-json` (daemon over D-Bus with a short timeout,
  then the cache file only), never runs a direct provider refresh inside plasmashell,
  skips parsing/UI rebuilds when the payload is unchanged, and backs off on failures
  (60 s → 120 s → 300 s) with a single in-flight request and watchdog.
- Suspend/resume detection refreshes providers after a large wall-clock jump.

## Sources

- OpenCode Go: <https://opencode.ai/docs/console/go/> and the usage endpoint
  `https://opencode.ai/zen/go/v1/usage` (verified live).
- OpenRouter API reference — Limits: <https://openrouter.ai/docs/api_reference/limits>
- Gemini API billing/rate limits: <https://ai.google.dev/gemini-api/docs/billing>,
  <https://ai.google.dev/gemini-api/docs/rate-limits>
- Antigravity CLI: local `agy usage --json` output (verified live).
- Codex CLI usage: `https://chatgpt.com/backend-api/wham/usage` (same endpoint used by
  Codex CLI).
- Claude Code usage: `https://api.anthropic.com/api/oauth/usage`.
- GitHub REST billing usage: <https://docs.github.com/en/rest/billing/usage>
- DeepSeek balance: <https://api-docs.deepseek.com/api/get-user-balance/>
- OpenAI costs API: <https://developers.openai.com/api/reference/resources/admin/subresources/organization/subresources/usage/methods/costs>
- Anthropic Usage and Cost API: <https://platform.claude.com/docs/en/manage-claude/usage-cost-api>
- Hermes Agent local state database (read-only).
