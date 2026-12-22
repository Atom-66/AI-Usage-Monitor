# Provider integration analysis

This document records how AI Usage Monitor obtains data for every provider, what is
actually available, and what is intentionally unavailable. No integration is simulated
and no browser cookies, password interception or token harvesting is used. The monitor
never calls an AI model to measure a quota and never generates paid model requests.

Status legend:

- **Verified live** — exercised against the real service/CLI on the development host.
- **Implemented, credential required** — official endpoint and parser implemented and
  unit-tested with fixtures; a live account credential was not available during the
  0.1.0 verification run.
- **Unavailable by design** — no public or authorized interface exists; the UI shows an
  explicit unavailable state and supports manual subscription entry.

| Provider | Auth methods | Usage / remaining | Reset | Subscription info | Cost / balance | Frequency / limits | 0.1.0 status |
|---|---|---|---|---|---|---|---|
| OpenCode Go | API key (`OPENCODE_GO_API_KEY`, key file, or KWallet/Secret Service) | Rolling 5-hour, weekly and monthly % used + remaining | Yes (server `resetsAt`) | Price/billing not exposed by API; manual entry | Local token usage by model; subscription cost optional manual | Read-only `GET /zen/go/v1/usage` + `/models`; default 5 min poll, backoff on errors | **Verified live** |
| OpenRouter | API key (management/owner key for account credits) | Key monthly/daily/weekly spend, key cap used/remaining, budgets | Key `limit_reset` when configured | Not exposed; manual entry | Account credits from `/api/v1/credits` (management key), key spend from `/api/v1/key` | Read-only GET; 5 min poll | **Implemented, credential required** (parser tested; missing key shown honestly) |
| Google AI Pro / Gemini | No public OAuth/usage API | Not available via API | No | Not exposed; manual | Prepay balance only in AI Studio | Do not poll; explicit unavailable state | **Unavailable by design** (verified no public API) |
| Google Antigravity | Existing Antigravity CLI login (`agy login`) | Shared 5-hour and weekly pools: Gemini models and Claude/GPT models | Yes (`reset_time`) | Plan name/status inferred from CLI; price/renewal not exposed → manual | No cost/balance in CLI | Runs `agy usage --json` (local CLI metadata, 0 model tokens), 5 min poll | **Verified live** |
| ChatGPT / Codex | Existing Codex CLI OAuth session (`~/.codex/auth.json`); read-only | 5-hour session + weekly windows from Codex backend usage endpoint; local Codex rollout token counts | Yes | Plan type from usage payload; price/renewal manual | Credits balance if reported; no API cost for consumer plan | Read-only GET; never refreshes or mutates OAuth tokens | **Implemented, credential required** (no Codex login on host) |
| Claude / Claude Code | Existing Claude Code OAuth session (`~/.claude/.credentials.json`); read-only | 5-hour, weekly, Opus/Sonnet weekly windows; local Claude Code log tokens | Yes | Plan type from credentials file; price/renewal manual | Extra usage credits limit if enabled | Read-only GET; expired token reported as expired, never refreshed | **Implemented, credential required** (no Claude login on host) |
| GitHub Copilot | Personal GitHub PAT with billing/Plan read permission (`GH_TOKEN` or key file) | Monthly AI credits and premium requests used; allowance maximum not returned by API | No reset time from API; monthly period shown | Plan price/renewal not exposed → manual | Net billed amount + list value; tokens per model | Read-only official billing API; 5 min poll (authenticated requests) | **Verified live** |
| DeepSeek API | API key (`DEEPSEEK_API_KEY`) | No subscription windows | No | Manual | Prepaid balance via `GET /user/balance` (CNY/USD, granted/topped-up) | Read-only GET; 5 min poll | **Implemented, credential required** |
| OpenAI API | Organization Admin API key (`OPENAI_ADMIN_KEY`) | No per-key usage endpoint; organization costs available | No | Manual | Organization daily cost buckets via `GET /v1/organization/costs` | Admin key required; regular API keys cannot read usage | **Implemented, credential required** (fixture tested) |
| Anthropic API | Organization Admin API key (`ANTHROPIC_ADMIN_KEY`) | Organization usage/cost reports; API keys cannot read them | No | Manual | Cost report via `GET /v1/organizations/cost_report` | Admin key required; 5 min poll | **Implemented, credential required** (fixture tested) |
| Hermes Agent | Local read-only Hermes SQLite databases (`~/.hermes/state.db`, `projects.db`, `kanban.db`) or remote read-only dashboard API with native PKCE browser sign-in | No subscription windows; local usage tokens or remote `/api/analytics/usage` totals/daily/by-model | Remote: `/api/status` and analytics period (30 days), no provider reset windows | Manual | Tokens, models, projects, active agents/tasks; cost when Hermes records non-zero billed cost | Local file reads (no network) or read-only `GET /api/analytics/usage?days=30` + `/api/status`; remote token set kept only in KWallet and refreshed via `/auth/native/refresh` | **Local verified live; remote parser/token flow tested, full login account-specific** |

## Detailed notes

### OpenCode Go

- Official usage endpoint: `GET https://opencode.ai/zen/go/v1/usage` with
  `Authorization: Bearer <key>`. Response: `usage.{rolling,weekly,monthly}` with
  `status`, `percent` (used 0–100) and `resetsAt`. The 5-hour window is the `rolling`
  window (20% of monthly allowance), weekly is 50% and monthly is the full allowance.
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
- Per-model analytics via `/api/v1/analytics/*` requires a management key; not queried
  in 0.1.0.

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
- Reads an existing Codex CLI OAuth session from `~/.codex/auth.json` (access token +
  account id) and calls the Codex usage endpoint used by the CLI
  (`https://chatgpt.com/backend-api/wham/usage`) read-only. If the token is rejected,
  the provider reports expired authorization and asks the user to run `codex login`;
  it never refreshes or rewrites credentials.
- Windows: `primary_window` / `secondary_window` labelled by `limit_window_seconds`
  (18000 → 5-hour, 604800 → weekly), `used_percent`, `reset_at`; plan type, credits
  balance, banked reset count.
- Optional local statistics parse `~/.codex/sessions/**/*.jsonl` (`token_count`
  events) and are marked as local/medium confidence.

### Claude / Claude Code

- Consumer Claude plans are separate from Anthropic API billing.
- Reads an existing Claude Code OAuth session from `~/.claude/.credentials.json`
  (`claudeAiOauth.accessToken`, `subscriptionType`, `expiresAt`) and calls
  `https://api.anthropic.com/api/oauth/usage` read-only (OAuth beta header,
  `User-Agent: claude-code/2.1.0`). Expired tokens are reported, never refreshed.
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
    and billing provider), `sessions` (daily totals, project id, cwd, activity).
  - `projects.db`: project names for project breakdown.
  - `kanban.db`: running/in-progress task counts.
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
- Failures: exponential backoff starting at the refresh interval, doubling per
  failure up to 1800 seconds; cleared on success.
- Cached snapshots are shown immediately after startup; local file-based providers
  (Hermes, OpenCode local stats, Antigravity CLI, Codex/Claude local logs) do not
  generate API cost.
- Reset countdowns are rendered client-side from `resetsAt`; no API polling is needed
  between refreshes.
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
