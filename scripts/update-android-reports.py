"""Render delivery reports from completed results without promoting historical APK runs."""
from pathlib import Path
import hashlib
import json
import argparse

ROOT = Path(__file__).resolve().parents[1]
ART = ROOT / 'artifacts'
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--smoke-dir', required=True)
parser.add_argument('--serial', required=True)
args = parser.parse_args()
apk = ART / 'Mednafen-Vulkan-1.32.1-android-debug.apk'
digest = hashlib.sha256(apk.read_bytes()).hexdigest()
rows = json.loads((ART / 'netplay/latest-summary.json').read_text('utf8'))
assert all(r['serial'] == args.serial for r in rows)
current = [r for r in rows if r['passed'] and r['matches_current_apk']]
historical = [r for r in rows if r['passed'] and not r['matches_current_apk']]
complete = len(current) == 13
smoke_dir = args.smoke_dir
smoke = json.loads((ART / f'smoke/{smoke_dir}/result.json').read_text('utf8'))
assert smoke['passed'] and len(smoke['tests']) == 14
assert all(t['passed'] for t in smoke['tests'])
assert smoke['serial'] == args.serial and smoke['installed_apk_sha256'] == digest
assert smoke['abi'] == 'arm64-v8a' and smoke['display'] == 0
assert json.loads((ART / 'native-validation.json').read_text('utf8'))['apk_sha256'] == digest
for test in smoke['tests']:
    directory = ART / 'smoke' / smoke_dir / test['case']
    output = (directory / 'stdout.txt').read_text('utf8', errors='replace')
    assert 'presentation=identity' in output, test['case']
    assert 'Vulkan swapchain: 1920x1080' in output, test['case']
    activity = (directory / 'activity-displays.txt').read_text('utf8')
    assert activity.index('org.mednafen.vulkan') < activity.index('Display #2'), test['case']
    assert 'overrideOrientation=SCREEN_ORIENTATION_LANDSCAPE' in activity, test['case']

def names(items):
    return ', '.join(r['case'] for r in items) or 'нет'

(ART / 'RETROID-ARM64-VALIDATION-RU.md').write_text(f'''# Retroid Pocket Duo: ARM64 и landscape

Установленный APK SHA256: `{digest}`.
Устройство `{args.serial}`, Android16/API36, arm64-v8a, Adreno722.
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

14/14 smoke PASS текущего APK: `{smoke_dir}`.
Каждый stdout содержит presentation=identity и swapchain1920×1080;
Activity dumps подтверждают display0 и SCREEN_ORIENTATION_LANDSCAPE.
Снимки NES, GB, GBA, PSX и Saturn просмотрены: надписи ориентированы
правильно, пропорции сохранены, свободное пространство заполнено чёрным.
Пример: `smoke/{smoke_dir}/gb/screen.png`.
Успешно проверены F5, штатный native return0 и отсутствие crash.

Для скриншотов задан physical display<CAPTURE_DISPLAY_ID>: на двух экранах
неуточнённый screencap добавлял warning перед PNG. SDL verbose отсутствовал
в logcat прошивки; native main теперь пишет подтверждение завершения
после SDL_Quit в stdout, и тест требует код0.
Регистрация SDL HID receivers адаптирована к Android16 export flags;
исключение hid_init перестало появляться. Все физические контроллеры
этим прогоном не проверены.

## Сеть

Полный PASS текущего APK на этом ARM64 устройстве: {len(current)}/13.
Сценарии: {names(current)}.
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
''', encoding='utf8')

table = '\n'.join(
    f"| {r['case']} | {r['shared_input_records']} | "
    f"{'текущий' if r['matches_current_apk'] else 'предыдущий'} | {r['report'].replace(chr(92), '/')} |"
    for r in rows if r['passed'])

validation = f'''# Проверка Android-сборки Mednafen Vulkan 1.32.1

APK: `Mednafen-Vulkan-1.32.1-android-debug.apk`, debug-подпись.
ABI: arm64-v8a и x86_64. Без меню; аргументы задаются до запуска.
Vulkan выбирается по умолчанию. ROM и BIOS в APK и исходный ZIP не включены.
SHA-256: `{digest}`.

## Среда и границы результата

Физический Retroid Pocket Duo, `{args.serial}`, Android 16/API 36,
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
Доказательства: `smoke/{smoke_dir}/result.json` и подкаталоги сценариев.
Проверены Vulkan swapchain, запуск игры, снимок экрана, F5, завершение native
main и отсутствие зафиксированного падения. Это короткие прогоны.

## Сеть с оригиналом 1.32.1

Неизменённый официальный Windows Mednafen 1.32.1 использует OpenGL;
Android использует Vulkan по умолчанию. Сервер: `gs.emu-land.net:4046`.
На текущем APK полный PASS: **{len(current)}/13** сценариев ({names(current)}).
{'На предыдущем APK полный PASS, повтор текущего ещё не завершён: ' + names(historical) + '.' if historical else ('Все 13 сетевых сценариев относятся к текущему APK.' if complete else 'Неподтверждённые сценарии не включены в число PASS.')}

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
{table}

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
'''
(ART / 'ANDROID-VALIDATION-RU.md').write_text(validation, encoding='utf8')

readme = ART / 'netplay/README.md'
text = readme.read_text('utf8')
start = text.index('Full suites currently passed:')
end = text.index('Example first full test', start)
text = text[:start] + f'''Full suites currently passed: {names(current)}.
These {len(current)}/13 full suites match the current APK SHA-256 `{digest}`.
Historical APK passes pending repetition: {names(historical)}.
Each full suite checks both entrant orders and rejoin (four sessions), with
independently captured matching running states. The inventory is
`latest-summary.json`; see `../ANDROID-VALIDATION-RU.md` for scope and limits.
Results cover supplied games on the physical Retroid Pocket Duo, Android 16
arm64-v8a, serial {args.serial}, upper display 0. Historical x86_64 runs
are excluded from this summary.

''' + text[end:]
text = text.replace('The priority matrix is running.',
                    'The current APK coverage is listed above.')
readme.write_text(text, encoding='utf8')

(ROOT / 'PROGRESS.md').write_text(f'''# Android Mednafen Vulkan — состояние

Пакетные проверки, без субагентов. Android 16, Vulkan по умолчанию.
Сервер gs.emu-land.net:4046. Оригинальный Windows Mednafen 1.32.1 не изменялся.

APK: artifacts/Mednafen-Vulkan-1.32.1-android-debug.apk
SHA256: {digest}
ABI: arm64-v8a и x86_64. Debug-подпись, без меню, аргументы до запуска.

14 smoke PASS: artifacts/smoke/{smoke_dir}.
Текущий APK: {len(current)}/13 полных сетевых PASS: {names(current)}.
Исторические PASS, ожидающие повтор: {names(historical)}.
Сводка: artifacts/netplay/latest-summary.json.
{'Финальная матрица завершена.' if complete else 'Финальная матрица выполняется.'}
Каталог основной матрицы: artifacts/netplay/retroid-arm64-final,
лог logs/retroid-netplay-final.log.
Исходный GG FAIL сохранён; повтор после исправления таймаута чтения
movie находится отдельно: artifacts/netplay/retroid-arm64-gg-repeat.
Тест ждёт записанных reset/power; строгий валидатор не ослаблялся.
Актуальный каталог каждого сценария указан в latest-summary.json.
Не запускать другие игры на {args.serial}
одновременно с сетевыми проверками.

PSX исправлен в source/mednafen/src/psx/cdc.cpp: порядок двух вызовов PRNG
в CD reset явно совпадает с официальным Win64. Актуальное доказательство PSX
указано в сводке latest-summary.json.
Подробности: artifacts/PSX-COMPATIBILITY-FIX-RU.md.

ARM64: физический Retroid Pocket Duo, Android16, Adreno722.
Только display0 1920×1080, жёсткий landscape и пропорциональный вывод Vulkan.
Smoke относится к установленному текущему APK. Сеть учитывается только
для этого устройства и текущего SHA. Более ранние Android вне задачи.
Неприоритетные ядра без подходящих ROM не проверены на Android.

Отчёты обновляет scripts/update-android-reports.py после summarize.
{'Все 13 сценариев текущего APK завершились полным PASS. Итоговый архив и его проверка создаются после обновления этого отчёта.' if complete else 'После матрицы: независимый аудит успешных case-каталогов, summarize, update-android-reports, package-android-source, проверка manifest/CRC.'}
Не пересобирать APK без изменения native/Java: это меняет хеш доказательств.
''', encoding='utf8')
print(f'Reports updated: {len(current)}/13 current APK full netplay passes')
