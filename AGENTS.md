# Deeemtee — заметки для агентов

## Сборка

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release --target Deeemtee_VST3 Deeemtee_Standalone dmt_render_test
```

JUCE лежит в `external/JUCE` (8.0.15, мелкий клон, в git не коммитится).
Тест: `build\dmt_render_test_artefacts\Release\dmt_render_test.exe demos`.

## Правила, которые нельзя нарушать

- `processBlock` не аллоцирует, не блокирует, не зовёт TTS. Всё, что нужно аудиопотоку,
  лежит в `PlaybackPlan`, который публикуется атомарно.
- Старые планы удалять только на message thread (`RenderManager::collectGarbage`).
- SAPI: любые вызовы (`Speak`, перечисление токенов) сериализованы `engineLock`,
  иначе падение 0xC0000409 при одновременном рендере из воркера и офлайн-экспорта.
- Длину WAV в памяти брать из `IStream::Stat`, а не из `GlobalSize`.
- Тишину обрезать **до** транспонирования и растяжения.
- Текст на ноте, который рисуется в paint, — только ASCII или `juce::String::fromUTF8`.

## Где что

- `PartModel` — ноты и undo на message thread, снапшоты `PartSnapshot` неизменяемы.
- `RenderManager` — воркер, кэш клипов, публикация плана, синхронный рендер для offline.
  Force note: TTS → trim → psola. Перед PSOLA голос замедляется через SAPI rate,
  если нота длинная (иначе остаётся большой коэффициент растяжения), и обрезается,
  если нота короче ~0.7 от натуральной фразы. Natural: resample → WSOLA.
- `PitchTracker` — f0 по автокорреляции на децимированном сигнале (8 кГц).
- `Psola` — TD-PSOLA: шаг гранул задаёт высоту, отдельная карта времени — длину,
  поэтому Fit и точная нота делаются за один проход. Метки пиков ищутся по знаковому
  максимуму (не `|x|`), иначе полюса чередуются и выход падает на октаву.
  Неозвученные участки (согласные) ресемплируются по той же карте времени, а не
  собираются гранулами: копирование окон даёт гребёнку на шуме.
- `SpeechEngine` — интерфейс; `SapiEngine` (Windows), `ToneEngine` (заглушка).
- `DeeemteeProcessor::processBlock` — планировщик по ppq + микширование.
- `PianoRoll` — сетка, ноты, редактирование текста.

## Известные особенности

- Окно standalone на DPI 125% корректно; скриншоты снимать через
  `tools/capture-window.ps1` (он делает процесс DPI-aware).
- Демо-партия грузится только в Standalone и только если партия пуста.
- Классические голоса ставятся пакетом WinTalker SAPI5 (x64). SSML prosody они
  игнорируют: высота только пересинтезом, темп — через SAPI SetRate.
- По умолчанию выбирается BadNews, затем GoodNews, Cellos.
