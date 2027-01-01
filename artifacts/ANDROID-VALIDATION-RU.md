# Проверка Android-сборки Mednafen Vulkan 1.32.1

APK: `Mednafen-Vulkan-1.32.1-android-debug.apk`, debug-подпись.
ABI: arm64-v8a и x86_64. Без меню; аргументы задаются до запуска.
Vulkan выбирается по умолчанию. ROM и BIOS в APK и исходный ZIP не включены.
SHA-256: `3b06b75ec834f43932febef290dec4d8c8a905a3db30a0d1577d4314721ecac4`.

## Среда и границы результата

Физический Retroid Pocket Duo, `android16-device`, Android 16/API 36,
arm64-v8a, Adreno 722. Только верхний display 0, 1920×1080.
Жёсткий landscape, Vulkan presentation identity и сохранение пропорций.
Второй экран не используется. Старые x86_64-прогоны в эту сводку не включены.
Более ранние Android исключены по указанию пользователя.
Подробности: [android-runtime.md](android-runtime.md),
[RETROID-ARM64-VALIDATION-RU.md](RETROID-ARM64-VALIDATION-RU.md).

## Проверка APK и запусков

Проверены CRC APK, состав обеих ABI, JNI/SDL exports, LOAD alignment ELF
не менее 16 КиБ, совпадение библиотек с jniLibs и SHA установленного APK.
Доказательства: `native-validation.json`, `installed-apk-audit.json`.

Финальный APK прошёл 14 smoke-сценариев: nes, snes, snes_faust, gb, gba,
md, sms, gg, pce, pce_fast, pce_cd, pce_fast_cd, psx, ss.
Доказательства: `smoke/retroid-arm64-final/result.json` и подкаталоги сценариев.
Проверены Vulkan swapchain, запуск игры, снимок экрана, F5, завершение native
main и отсутствие зафиксированного падения. Это короткие прогоны.

## Сеть с оригиналом 1.32.1

Неизменённый официальный Windows Mednafen 1.32.1 использует OpenGL;
Android использует Vulkan по умолчанию. Сервер: `gs.emu-land.net:4046`.
На текущем APK полный PASS: **13/13** сценариев (gb, gba, gg, md, nes, pce, pce_cd, pce_fast, pce_fast_cd, psx, sms, snes_faust, ss).
Все 13 сетевых сценариев относятся к текущему APK.

Каждый полный PASS включает 4 сессии: оба порядка входа и повторное
подключение, независимые F5-состояния, передачу состояния в обе стороны,
контроллеры (swap/dupe/drop/take), reset/power и совпадающие записи ввода.
Сохранённые независимые пары повторно проверяются
`scripts/audit-netplay-evidence.py`; результаты лежат рядом с result.json.
Критерий сравнения CPU/RAM/звука не ослаблялся.

В двух прежних прогонах Saturn (`20261231-162738-matrix/ss` и
`20261231-170708-matrix/ss`) отсутствовали reset/power либо power в Android
movie. Эти прогоны сохранены как FAIL. Увеличения удержания F10/F11 до секунды
оказалось недостаточно. В тесте устранена гонка: остановка movie не входит
в очередь сетевых команд и могла обогнать их обработку. Теперь тест ждёт
подтверждения каждого события в текущей Android movie до следующего действия.
Ожидание ограничено 90 секундами с учётом буфера4096 байт FileStream,
повторной отправки клавиш нет. У GG2 байта на кадр; исходный таймаут30с
был меньше времени заполнения буфера34.13с. Закрытая movie первого
Retroid GG FAIL уже содержит[1,2]; этот FAIL сохранён, нужен полный повтор.
См. [RETROID-ARM64-VALIDATION-RU.md](RETROID-ARM64-VALIDATION-RU.md).
Проверка
закрытой movie по-прежнему требует ровно [reset, power]. APK, ядро Saturn,
сетевой протокол и формат состояний при этом не менялись.
Подробности и пределы диагностики: [SATURN-TEST-FIX-RU.md](SATURN-TEST-FIX-RU.md).
Закрытые movie дополнительно проверяет `scripts/audit-netplay-movies.py`:
те же состояния, команды, маршрутизация управления и общие записи ввода.

| Сценарий | Общие записи ввода | APK | Отчёт от корня проекта |
|---|---:|---|---|
| gb | 5853 | текущий | artifacts/netplay/retroid-arm64-final/gb/result.json |
| gba | 14804 | текущий | artifacts/netplay/retroid-arm64-final/gba/result.json |
| gg | 11198 | текущий | artifacts/netplay/retroid-arm64-gg-repeat/gg/result.json |
| md | 5371 | текущий | artifacts/netplay/retroid-arm64-final/md/result.json |
| nes | 6688 | текущий | artifacts/netplay/retroid-arm64-final/nes/result.json |
| pce | 8776 | текущий | artifacts/netplay/retroid-arm64-final/pce/result.json |
| pce_cd | 9178 | текущий | artifacts/netplay/retroid-arm64-final/pce_cd/result.json |
| pce_fast | 11201 | текущий | artifacts/netplay/retroid-arm64-final/pce_fast/result.json |
| pce_fast_cd | 13228 | текущий | artifacts/netplay/retroid-arm64-final/pce_fast_cd/result.json |
| psx | 5424 | текущий | artifacts/netplay/retroid-arm64-final/psx/result.json |
| sms | 8866 | текущий | artifacts/netplay/retroid-arm64-final/sms/result.json |
| snes_faust | 4918 | текущий | artifacts/netplay/retroid-arm64-final/snes_faust/result.json |
| ss | 25740 | текущий | artifacts/netplay/retroid-arm64-final/ss/result.json |

Машиночитаемая сводка: `netplay/latest-summary.json`.
Один сценарий использует одну предоставленную игру; это не доказательство
совместимости всех игр, настроек и будущих сессий.
Штатный `snes` имеет ограничение ручных сетевых состояний оригинальной 1.32.1;
полная сетевая проверка выполнена для `snes_faust`.

## Исправление PSX и исходники

При Android-переносе изменён один файл ядра относительно Vulkan-архива:
`src/psx/cdc.cpp`. Явно задан порядок потребления PRNG при CD reset,
совпадающий с машинным кодом официального Win64 клиента. Это устранило
рассинхронизацию PSX при повторном входе; протокол и формат состояний сохранены.
См. [PSX-COMPATIBILITY-FIX-RU.md](PSX-COMPATIBILITY-FIX-RU.md) и
[NETPLAY-AUDIT-RU.md](NETPLAY-AUDIT-RU.md).

Неприоритетные PC-FX, Virtual Boy, Lynx, Neo Geo Pocket, WonderSwan и Apple II
не проверялись на Android: подходящих пользовательских ROM нет.
Сборка и команды запуска: [README-ANDROID-RU.md](../README-ANDROID-RU.md).
