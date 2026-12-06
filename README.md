# Braille Reader (working name)

Android app that reads embossed braille with the phone camera and speaks it.

- **Snapshot mode**: short spoken cues help line up the page, then the picture is taken automatically (or double-tap the camera view / press Read now).
- **Live mode**: reads continuously and speaks new text as it becomes clear.
- Finds dots from the shadows they cast, tells raised dots from dents (the back of a double-sided page), works out which way up the page is, and whether it is contracted or uncontracted UEB, using an English word list to pick the reading that makes sense.
- Braille-to-text by [liblouis](https://liblouis.io) (LGPL-2.1, built as a separate shared library).
- English word list from [wordfreq](https://github.com/rspeer/wordfreq) (CC BY-SA 4.0).

## Layout
- `app/src/main/cpp/braille_engine.*` – dot detection and cell-grid fitting
- `app/src/main/cpp/reader.*` – liblouis back-translation and context scoring
- `app/src/main/java/...` – camera, guidance cues, speech, settings
- `tools/` – desktop test harness (synthetic photos and the Angelina dataset)

## Install
Each push to `main` builds a signed APK and publishes it as the `latest` release.
