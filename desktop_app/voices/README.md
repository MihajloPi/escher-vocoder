# Voices in the test app

None of these speakers, and neither of the two languages Polish and Japanese,
was used to train the model. All are [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/); each was converted to 16 kHz,
trimmed and brought to the same loudness.

| File | From |
|---|---|
| `1_Low_voiced_man.wav` | LibriSpeech train-clean-360, speaker 7832, 7832-114468-0000 |
| `2_Polish_man.wav` | FLEURS, pl_pl, 5966558562634914374 |
| `3_Japanese_woman.wav` | FLEURS, ja_jp, 18091133708988275999 |

To add a voice, put another WAV file here and build again (`desktop_app/macos/build.sh`, or
`cmake --build build` for the desktop app).
