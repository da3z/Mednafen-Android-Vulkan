# Retroid Pocket Duo: ARM64 и landscape

Установленный APK SHA256: `3b06b75ec834f43932febef290dec4d8c8a905a3db30a0d1577d4314721ecac4`.
Устройство `android16-device`, Android16/API36, arm64-v8a, Adreno722.
Верхний экран display0, 1920×1080; второй экран не используется.

## Причина и исправление поворота

Нативная панель сообщает Vulkan currentTransform=0x2 (90 градусов).
Прежний renderer указывал это значение в preTransform, хотя рисовал кадр
в логических landscape-координатах. Android считал кадр уже повёрнутым:
Activity была landscape, а изображение игры оставалось боком.

В Android Vulkan swapchain теперь используется IDENTITY preTransform,
поддержанный этой поверхностью (supported=0x1ff). Поворот панели выполняет
Android compositor. Отдельно закреплён landscape в manifest и SDL Activity,
оставлен один LandscapeLeft hint. Масштабирование canvas равномерное,
fullscreen и stretch=aspect выбираются на Android по умолчанию.
Для поверхности без поддержки identity renderer явно сообщает ошибку.

## Проверка на устройстве

14/14 smoke PASS текущего APK: `retroid-arm64-final`.
Каждый stdout содержит presentation=identity и swapchain1920×1080;
Activity dumps подтверждают display0 и SCREEN_ORIENTATION_LANDSCAPE.
Снимки NES, GB, GBA, PSX и Saturn просмотрены: надписи ориентированы
правильно, пропорции сохранены, свободное пространство заполнено чёрным.
Пример: `smoke/retroid-arm64-final/gb/screen.png`.
Успешно проверены F5, штатный native return0 и отсутствие crash.

Для скриншотов задан physical display<CAPTURE_DISPLAY_ID>: на двух экранах
неуточнённый screencap добавлял warning перед PNG. SDL verbose отсутствовал
в logcat прошивки; native main теперь пишет подтверждение завершения
после SDL_Quit в stdout, и тест требует код0.
Регистрация SDL HID receivers адаптирована к Android16 export flags;
исключение hid_init перестало появляться. Все физические контроллеры
этим прогоном не проверены.

## Сеть

Полный PASS текущего APK на этом ARM64 устройстве: 13/13.
Сценарии: gb, gba, gg, md, nes, pce, pce_cd, pce_fast, pce_fast_cd, psx, sms, snes_faust, ss.
Оригинальный официальный Windows1.32.1 не изменён, использует OpenGL;
Android использует Vulkan. Сервер gs.emu-land.net:4046.
Каждый PASS включает оба порядка входа и rejoin, всего4 сессии.
Подробные результаты: ANDROID-VALIDATION-RU.md и
netplay/latest-summary-android16-device.json. Исторические x86_64 PASS не учитываются.
Изменения поворота находятся в Android/видеодрайвере; ядра и сетевой
протокол при этом исправлении не менялись. Ранее исправленный порядок
PRNG PSX описан отдельно в PSX-COMPATIBILITY-FIX-RU.md.
Результат ограничен предоставленными играми и проверенными сценариями.

## Таймаут чтения открытой movie Game Gear

Исходный прогон retroid-arm64-final/gg сохранён как FAIL: 30 секунд
оказалось недостаточно для видимости команды power в открытой movie.
После штатного закрытия в том же файле подтверждена последовательность[1,2].
FileStream использует буфер4096 байт, GG пишет2 байта на кадр;
при60fps заполнение занимает34.13с. Это буферизация записи, а не измерение
задержки сервера. Ожидание увеличено до90с; точная последовательность,
закрытая movie и сравнение состояний проверяются прежними валидаторами.
APK не менялся. Доказательство: retroid-movie-buffer-analysis.json.
В первой сессии полного повтора power стала видна через32.688с,
что превышает прежний лимит30с и соответствует времени буферизации.
Отдельный полный повтор GG выбирается сводкой по текущим SHA и serial.
