# AI Usage Monitor website design system

The site is a static, self-contained `website/` directory (no build step, no node/npm
dependencies, no external requests). It follows the shared **Atomic Visual System v3 —
"Matte Technical"** language: flat matte surfaces, 1 px hairlines, a muted violet product
accent, genuine portrait app screenshots and dense, engineering-first typography. All CSS is
inline per page; fonts and images are self-hosted.

## Tokens

Defined in `:root` in `index.html`, `pl/index.html` and `404.html` (keep the three in sync).
Token names match the shared v3 contract:

| Token | Value | Use |
|---|---|---|
| `--color-bg` | `#101214` | Page background, terminal/code fill, inactive control fill |
| `--color-surface` | `#181B1E` | Cards, panels, header/footer surfaces, screenshot frames |
| `--color-surface-hover` | `#22262A` | Hover state for nav items, tabs, secondary buttons |
| `--color-border` | `#30363C` | 1 px hairline borders and dividers |
| `--color-border-strong` | `#5F6C79` | Borders of interactive controls (≥ 3:1 against `--color-bg`) |
| `--color-text` | `#E8EAED` | Primary text |
| `--color-text-muted` | `#9BA3AC` | Secondary text, captions, metadata |
| `--color-accent` | `#9384D6` | Brand accent: icons, focus ring, active marker, primary button fill |
| `--color-accent-strong` | `#B2A6E8` | AA-safe accent **text** tint (≥ 7:1 on `--color-bg`) |
| `--color-on-accent` | `#120F1E` | Dark ink on accent fills |
| `--color-success` | `#7FC49A` | "Verified live" status badges only |
| `--color-warning` | `#E4B45F` | "Credential/login required" badges and verification callout border |
| `--color-danger` | `#E58585` | Reserved for error states; never used for branding |
| `--font-sans` | `"Inter", ui-sans-serif, system-ui, …` | UI and prose |
| `--font-mono` | `"JetBrains Mono", ui-monospace, …` | Code, commands, IDs, eyebrows, badges, metadata |
| `--radius-sm` | `4px` | Badges, inline code, copy button |
| `--radius-button` | `6px` | Buttons, tabs, nav links, language switcher |
| `--radius-card` | `8px` | Cards, panels, terminal, callouts, tables/asset rows |
| `--radius-lg` | `12px` | Reserved for composed panels; screenshot frames use `10px` |
| `--space-1` … `--space-9` | `4 / 8 / 12 / 16 / 24 / 32 / 48 / 64 / 96px` | Spacing scale |
| `--container-width` | `1280px` | `.wrap` max width (24px gutters, 18px ≤ 640px) |
| `--header-height` | `64px` | Sticky header and scroll-padding offset |
| `--transition-fast` / `--transition-normal` | `120ms` / `180ms` | Hover/focus transitions only |

Status colours are semantic and never reuse the brand accent. Unavailable providers use a
neutral dashed badge plus text, never colour alone.

## Typography

- H1: `clamp(2.375rem, 4.5vw, 3rem)` — 38–48px, tight tracking.
- H2: `clamp(1.75rem, 3vw, 2rem)` — 28–32px.
- H3 / card and feature titles: `1.25rem` (20px); small cards `1.125rem`.
- Body: 16px / 1.6; lead 16px / 1.65; card and feature copy 15px / 1.55.
- Buttons and tabs: 14px, weight 600; 36–42px height.
- Metadata, badges, eyebrows, captions: 12–13px, mostly mono.
- Tracking is normal except small-caps mono labels (`.04–.07em`).

## Components & conventions

- **Header/nav:** 64px sticky bar, solid `--color-bg`, 1px bottom hairline — no blur or
  translucent fills. Links: Features, Plasma applet, Providers, Install, Download, FAQ, an
  EN/PL language switcher and a GitHub CTA. ≤ 860px collapses to a 40px menu button
  controlling `#primary-nav` with `aria-expanded`, `aria-controls`, Escape-to-close,
  link-click close and outside-click close. Skip link targets `#main`.
- **Buttons:** `.btn-primary` (accent fill, dark ink), `.btn-secondary` (surface + strong
  border). Hover/active/disabled/`:focus-visible` states defined. No pills; radius 6px.
- **Sections:** 64px vertical padding (48px ≤ 640px) with 1px hairline separators; headings
  capped at 760px measure. No gradient or glow backgrounds.
- **Hero:** asymmetric two-column layout at desktop — eyebrow, headline, lead, CTAs and a
  copyable install command on the left; a bordered "Project snapshot" specification card
  (stack, backend, applet, app, storage, providers, license, version, telemetry) on the
  right. Collapses to one column ≤ 900px.
- **Eyebrows:** mono uppercase label with a 6px square accent marker.
- **Cards:** 1px hairline, 8px radius, 20px padding, no shadows. Provider table, config and
  download sections use the same flat surface treatment.
- **Screenshots:** genuine captures of the running app are **portrait app windows
  (1120×1560, a 2× HiDPI render of the 560×780 window)**. They keep their natural aspect ratio at `max-width: 320px`, are never
  stretched, cropped or forced to 16:10, and sit in 1px-bordered frames with a 10px radius.
  The layout is a 320px lead (`usage.png`), a 3-up row (`subscriptions.png`, `history.png`,
  `settings.png`) and a 2-up row (`detail.png`, `usage-pl-light.png`); captions state
  "sample data" / "dane przykładowe" and note that no keys or tokens are shown. Figures stay
  hidden until the image loads; missing files remove the figure and the section hides when
  no captures remain.
- **Tabs/terminal:** install uses a two-column layout at desktop (requirements + installer
  note left, keyboard-accessible tabs and terminal right; single column ≤ 900px). Tabs use
  `role="tablist"`/`tab`/`tabpanel` with roving `tabindex`, arrow/Home/End keys and
  `aria-selected`. Code blocks scroll horizontally inside the terminal rather than widening
  the page.
- **Providers table:** three clearly separated status groups — Verified live (four),
  Implemented / parser tested with credential or login required (six), Unavailable by design
  (Google AI Pro / Gemini API). The table scrolls inside `.table-wrap`.
- **FAQ:** two-column layout at desktop (heading left, accordion right; single column
  ≤ 900px). Native `<details>/<summary>` with a mono `+`/`−` marker and a 74ch answer cap.
- **Footer:** brand, independence disclaimer, text links (GitHub, releases, docs, license,
  "Part of the Atom-66 ecosystem" → `https://atomcode.pl`) and a mono meta row.

## Motion & accessibility

- Transitions are limited to colour/background/border at 120–180ms; there is no
  scroll-jacking, marquee or decorative animation. `prefers-reduced-motion: reduce` disables
  smooth scrolling and transitions.
- Focus indicator is a 2px `--color-accent` outline with 2px offset (inset for summaries and
  tab panels). Interactive control borders use `--color-border-strong`.
- Landmarks: `<header>`, `<nav>`, `<main id="main">`, `<footer>`. One `<h1>` per page;
  headings do not skip levels.
- Targets are ≥ 36–42px high; nav links, tabs, summary toggles and buttons are keyboard
  operable.
- Headings use `text-wrap: balance` and prose uses `text-wrap: pretty` where supported.
- No horizontal overflow from 360px to 1920px: grids use `minmax(0, 1fr)`, long commands
  ellipsize in `.cmd-box`, code scrolls inside `.terminal`/FAQ/table wrappers, and inline
  code wraps.

## Assets, fonts & CSP

- `logo.svg` is copied unchanged from `assets/icons/ai-usage-monitor.svg`; `favicon.svg` is a
  simplified derivation of the same gauge mark in the same colours.
- `fonts/` holds the Inter and JetBrains Mono variable woff2 files (latin and latin-ext
  subsets) with their SIL Open Font License texts (`LICENSE-inter.txt`,
  `LICENSE-jetbrains-mono.txt`). They are declared with `@font-face` and `font-display: swap`.
- `_headers` keeps the strict CSP (`default-src 'self'`, inline styles/scripts allowed,
  `font-src 'self'`, `img-src 'self' data:`). The site loads no third-party scripts, fonts,
  styles or images; external links are plain anchors with `rel="noopener"`.
- Fonts are cached for one year under `/fonts/*`; HTML is revalidated on every request;
  screenshots are cached for one day under `/shots/*`.
- All pages carry `noindex, nofollow` and `robots.txt` disallows crawling.

## Files

- `index.html` — English landing page (`/`).
- `pl/index.html` — Polish landing page (`/pl/`), equivalent content and section ids.
- `404.html` — static not-found card linking to `/` and `/pl/`.
- `robots.txt` — `Disallow: /`.
- `_headers` — security headers, CSP and cache policy.
- `logo.svg`, `favicon.svg` — brand mark and simplified favicon.
- `shots/*.png` — real app captures: `usage.png`, `subscriptions.png`, `history.png`,
  `settings.png`, `detail.png`, `usage-pl-light.png` (440×760, sample data).
- `fonts/` — self-hosted Inter + JetBrains Mono woff2 and license texts.
- `check.py` — deterministic stdlib-only static checker (`python3 check.py` from `website/`).

## Brand assets

- Mark: gauge logo from the shared AI Usage Monitor logo pack. `website/logo.svg` (and
  `assets/icons/ai-usage-monitor.svg`) is the dark rounded tile version; the symbolic
  applet/tray variant `assets/icons/ai-usage-monitor-symbolic.svg` recolours with
  `currentColor` and stays readable at 16, 24 and 32 px.
- Web icons: `favicon.svg`, `favicon.ico`, `icon-16.png`, `icon-32.png`, `icon-48.png`,
  `apple-touch-icon.png` (180), `icon-192.png`, `icon-512.png`, plus the 1200×630
  `og-image.png` referenced by `og:image` / `twitter:image` metadata on both pages.
