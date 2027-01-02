"""Tie Slang runtime/UI/network evidence to the exact delivered ARM64 APK."""
from pathlib import Path
import hashlib,json,zipfile
R=Path(__file__).resolve().parents[1]
def read(name):return json.loads((R/'artifacts'/name).read_text('utf8'))
sha=hashlib.sha256((R/'artifacts/1.32.1.apk').read_bytes()).hexdigest()
assert sha==hashlib.sha256((R/'artifacts/Mednafen-Vulkan-1.32.1-android-debug.apk').read_bytes()).hexdigest()
checks={}
for name,field in [('smoke/slang-arm64/result.json','installed_apk_sha256'),('smoke/slang-off-arm64/result.json','installed_apk_sha256'),('shader-ui/result.json','apk_sha256'),('gamepad-tests/result.json','apk_sha256')]:
 x=read(name);assert x['passed'] and x[field]==sha,name;checks[name]=True
for case in ('nes','psx','ss'):
 folder=R/'artifacts/smoke/slang-arm64'/case
 assert (folder/'stderr.txt').stat().st_size==0 and (folder/'crash.txt').stat().st_size==0
 assert 'Vulkan Slang frame:' in (folder/'stdout.txt').read_text('utf8')
net=read('netplay/slang-arm64/result.json');assert net['passed']
sessions=records=0
for case in ('nes','psx'):
 x=read('netplay/slang-arm64/'+case+'/result.json')
 assert x['passed'] and x['installed_apk_sha256']==sha and x['android_slang_preset'].endswith('/crt-guest-advanced.slangp')
 assert x['reference_sha256']=='4ac5560a1f0f23de7e86cb8d3550ad06ec327242f7622852da09cafbf3a15bdf'
 assert x['sound_enabled'] and x['desktop_sound_volume']==0 and x['display']==0
 assert len(x['orders'])==2
 for order in x['orders']:
  assert order['passed'] and order['audio']['android_enabled'] and len(order['connections'])==2
  for c in order['connections']:
   assert c['shared_input_records']>0 and c['android_menu_open']
   sessions+=1;records+=c['shared_input_records']
   evidence=R/'artifacts/netplay/slang-arm64'/case/order['order']/f"connection-{c['attempt']}-independent-match.json"
   assert json.loads(evidence.read_text())['matching_capture_indices']
 with (R/'artifacts/netplay/slang-arm64'/case).joinpath('stock-first/android/stdout.txt').open(encoding='utf8') as f:assert 'Vulkan Slang frame:' in f.read()
with zipfile.ZipFile(R/'artifacts/1.32.1.apk') as z:
 assert {p.split('/')[1] for p in z.namelist() if p.startswith('lib/')}=={'arm64-v8a'}
 assert not any(p.lower().endswith(('.slangp','.slang','.cue','.nes','.sfc','.bios')) for p in z.namelist())
report={'passed':True,'apk_sha256':sha,'serial':read('smoke/slang-arm64/result.json')['serial'],'api':36,'abi':'arm64-v8a','display':0,'resolution':[1920,1080],
 'preset':'crt/crt-guest-advanced.slangp','preset_passes':12,'runtime_cases':['nes','psx','ss'],'no_shader_regression':['nes','psx','ss'],
 'network_cases':['nes','psx'],'network_sessions':sessions,'network_input_records':records,'network_sound_enabled':True,'network_menu_open':True,
 'stock_windows_sha256':'4ac5560a1f0f23de7e86cb8d3550ad06ec327242f7622852da09cafbf3a15bdf',
 'ui_checks':len(read('shader-ui/result.json')['checks']),'overlay_regression_checks':len(read('gamepad-tests/result.json')['checks']),
 'evidence':checks,'limitations':['Other cores were not network-retested for this APK.','Other presets depend on device capabilities and have not been individually tested.'],
 'resolved_failure':'Initial APK used an absolute Windows DT_NEEDED path for librashader. Fixed IMPORTED_NO_SONAME; all reported tests use the corrected APK.'}
(R/'artifacts/shader-validation.json').write_text(json.dumps(report,ensure_ascii=False,indent=2)+'\n',encoding='utf8')
print(json.dumps(report,ensure_ascii=False,indent=2))

(R/'artifacts/SHADERS-VALIDATION-RU.md').write_text(f"""# Slang / ARM64: проверка итогового APK

APK: `1.32.1.apk`, SHA-256 `{sha}`.
Устройство: Retroid Pocket Duo, Android 16/API 36, ARM64, только display 0, 1920×1080 landscape.

Встроена librashader 0.12.0 с Vulkan runtime. На устройстве запущен настоящий
`crt/crt-guest-advanced.slangp`: 12 проходов, 4 LUT и исходные зависимости.
35 тестовых файлов побайтно сверены с пользовательской коллекцией shaders_slang.
Коллекция, BIOS и игры в APK не включены.

## Результаты

- NES, PSX, Saturn: запуск с шейдером, отрисовка, сохранение состояния и штатное завершение — PASS.
- Те же три ядра без Slang — PASS.
- NES и PSX против оригинального Windows Mednafen 1.32.1 на gs.emu-land.net:4046:
  {sessions} сессий, {records} совпавших записей ввода — PASS.
- Проверены оба порядка подключения, повторный вход, сохранение/загрузка,
  независимые состояния игровых ядер и записи сетевого ввода.
- Android: звук включён, громкость эмулятора 100%, системная громкость устройства 4/15 (~25%).
  Windows: звук заглушён. Меню Android открывалось без паузы SDL во время сети.
- Выбор пресета, сохранение после перезапуска, отключение, независимость других ядер
  и блокировка изменений при работающем эмуляторе: {report['ui_checks']} проверок — PASS.
- Регрессия оверлеев: {report['overlay_regression_checks']} проверок — PASS.

SHA-256 неизменённого Windows EXE:
`{report['stock_windows_sha256']}`.

## Использование

Пользователь копирует .slangp вместе с .slang, include и LUT в `Mednafen/shaders`,
сохраняя относительную структуру папок. Полный путь общей папки определяется Android.
Для каждого из 18 ядер в Systems есть «Vulkan / RetroArch Slang».
Пункт «Выключить» находится в выборе пресета. Настройка применяется при следующем запуске.
Включение, выключение и смена во время игры запрещены; в игровом меню этих действий нет.
По умолчанию путь пустой, шейдер выключен.

## Область проверки

Эта новая сборка проверена по сети для NES и PSX. Старые полные прогоны других ядер
сохраняют свои исходные хеши APK и не выдаются за проверку новой сборки.
Другие Slang-пресеты могут требовать возможностей GPU, отсутствующих на конкретном устройстве;
вся коллекция по отдельности не проверялась. Ошибка загрузки пресета не включает другой видеодрайвер.

Первый неуспешный прогон сохранён в `smoke/slang-arm64-loader-failed`.
Причина: абсолютный Windows DT_NEEDED путь библиотеки при линковке.
Исправлено IMPORTED_NO_SONAME; все результаты выше относятся к исправленному APK.

Машиночитаемый итог: `shader-validation.json`.
Сырые результаты: `smoke/slang-arm64`, `smoke/slang-off-arm64`,
`netplay/slang-arm64`, `shader-ui/result.json`, `gamepad-tests/result.json`.
""",encoding='utf8')
