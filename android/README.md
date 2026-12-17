# YaJarvis — Android 9 Yandex Station Max (`yandexstation_2`) Adaptation

Адаптация `YaJarvis` (`jarvisd-arm64`) для рутованной **Яндекс Станции Макс** на **Android 9** (в том числе с апгрейдом Quasar `1.149.1.35`) без модификации системного `maind` и без ALSA `aplay`.

## Компоненты в `android/`

- `vqe_bridge.c` → `vqe-bridge`: нативный ARM64-демон (NDK API 28), который подключается к локальному Quasar (`yio_audio` `127.0.0.1:9850`, либо fallback `audiod` `127.0.0.1:9876`), подписывается на поток `vqe` (`IOAudioChannelsData`, 16 кГц s16le mono) и пересылает чанки по 320 байт (10 мс) в `AF_UNIX` `SOCK_DGRAM` `/data/local/tmp/jarvisd/mic.sock`.
- `mini1-pcm`: обёртка вывода звука для `jarvis/core/src/audio.rs` (`/data/opt/jarvisd/mini1-pcm <rate>`), перенаправляющая PCM в Android `/product/bin/aaudio-sink --tts --rate <rate> --channels 1`.
- `jarvisd-android.sh`: менеджер запуска/остановки (`start|stop|restart|status`) с пробросом DNS (`127.0.0.1:53 -> 18053` для статического musl-бинарника на Android, где нет `/etc/resolv.conf`).
- `build.sh`: сборка `vqe-bridge-arm64` через Android NDK.

## Сборка и установка

1. Собрать `vqe-bridge-arm64` на macOS/Linux:
   ```sh
   sh android/build.sh
   ```
2. Скачать `jarvisd-arm64` из релизов (`newfpv/YaJarvis`) в `build/jarvisd-arm64` и проверить `SHA256SUMS`.
3. Скопировать на колонку в `/data/opt/jarvisd/`:
   - `jarvisd` (`build/jarvisd-arm64`, `chmod 0755`)
   - `vqe-bridge` (`android/vqe-bridge-arm64`, `chmod 0755`)
   - `mini1-pcm` (`android/mini1-pcm`, `chmod 0755`)
   - `jarvisd-android.sh` (`android/jarvisd-android.sh`, `chmod 0755`)
   - `wake.bin`, `oww.bin`, `wake_oww.bin` (из `models/`)
4. Запустить:
   ```sh
   /system/bin/sh /data/opt/jarvisd/jarvisd-android.sh start
   ```
5. Веб-панель доступна на `http://<IP-станции>:8081` (порт `8080` занят штатным `maind`).
