---
description: Help translate the XZG web interface on Weblate
---

# Translate XZG

The web interface is available in **14 languages**: English, Ukrainian, Chinese, Spanish, Portuguese, Russian, French, German, Japanese, Turkish, Italian, Polish, Czech and Hungarian. English is the source; other languages are translated by volunteers (and partly by AI, see below). Every language file is complete: texts not yet translated are shown in English.

All translation work happens in **Weblate**; no coding or GitHub needed.

[![Translation status](https://hosted.weblate.org/widget/xzg-fw/web/svg-badge.svg)](https://hosted.weblate.org/engage/xzg-fw/)

## Current progress

![Translations per language](https://hosted.weblate.org/widget/xzg-fw/multi-auto.svg)

Details: **[hosted.weblate.org/projects/xzg-fw/](https://hosted.weblate.org/projects/xzg-fw/)** (component **web**).

## How to join

1. Open [xzg-fw on Weblate](https://hosted.weblate.org/projects/xzg-fw/) and sign in (free, for example with GitHub).
2. Open the component **web** and choose your language.
3. Click a missing or wrong string, translate it and press **Save**. Check machine suggestions before using them.
4. Not sure? Use **Suggest** instead of **Save** so others can vote.

!!! tip "Good translations"
    - Keep placeholders such as <code>&#123;&#123;n&#125;&#125;</code> or <code>&#123;&#123;v&#125;&#125;</code> unchanged.
    - Keep product names: XZG, UZG, Zigbee2MQTT, ZHA, Home Assistant, WireGuard.
    - Texts sit on small cards and narrow fields: short and clear beats long and exact.
    - Use the English text and screenshot next to the string for context.

!!! warning "Machine-translated, waiting for review by meatbags"
    In December 2026 all missing strings in the 13 non-English languages were filled in with AI models:

    - **Qwen 3.8 27B** (run locally): the bulk of the translations;
    - **Claude Sonnet 5.6**: one label (device pictures) in every language.

    Expect mistakes. If you speak one of these languages, please check it on Weblate.

## How translations flow

| Direction | Path |
|---|---|
| English → Weblate | English texts (`websrc/json/en.json`) are changed only in the code, by pull request, and are sent to Weblate automatically. |
| Weblate → firmware | Weblate commits to the `i18n` branch; a pull request **fix(i18n): translations from Weblate** brings them into `main`. |
| Firmware → device | With the next [firmware release](builds.md#release-channels). |

!!! note "Do not edit language files by hand"
    Files such as `websrc/json/de.json` are written by Weblate; manual changes are overwritten. Use Weblate.

!!! warning "Integration in progress"
    The automatic repository ↔ Weblate link is still being set up. Until then translations are merged by hand; nothing saved in Weblate is lost.

## Adding a new language

1. In Weblate: component **web** → *Start new translation*. If your language is missing, ask in the [Telegram chat](https://t.me/xzg_fw) or a [GitHub issue](https://github.com/xyzroe/XZG/issues).
2. Translate the main menu, status bar and common buttons first.
3. The language appears in the web interface after it is added to the `languages` array in `websrc/js/functions.js` (pull request or ask the community). The file code must match the list (for example `cz.json` for Czech).

## Where the language is chosen

In **Settings → General → Interface language**; it is stored on the device. The gateway downloads the chosen language file from GitHub and keeps only that one. Details: [Web interface](web-interface.md#languages).

!!! note "This wiki"
    The wiki is English only. Corrections go as pull requests against the `mkdocs` branch.
