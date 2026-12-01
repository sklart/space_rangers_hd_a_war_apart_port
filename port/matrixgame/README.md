# MatrixGame: нативный перенос и Windows x86 reference

> Актуальный freeze на 02.11.2026: **E610 SOFTWARE PASS / HARDWARE PENDING**.
> Standalone Quick Smoke и Interactive собираются отдельно, без Campaign/Gov entry.
> [Два ручных запуска и сбор журналов](../../docs/archive/matrixgame-renderer/guides/matrixgame-e610-switch-test-readme.ru.md),
> [точная граница E610](../../reports/matrixgame-e2e610-native-ui-pump.md).
> Приведённые ниже ранние этапы сохраняют исторические границы своих ревизий.


## Текущий статус на 25.10.2026

E2E-5.21 **PARTIAL**: добавлен `InitializeNativeGame` без D3D identities/Win32 hooks,
сохранены оригинальные Init и form Draw. Реальные SwitchWindow/DekoDevice
(libnx window, device/queue, color/depth/swapchain) включены в отдельный SDK ELF;
полные Init/frame dependencies связаны, strong undefined=0. Host sanitizer и
ARM64/QEMU ранее проверили два original Init prefix/явный отказ caps/cleanup.
Теперь `ReadCaps` реализован с проверкой настоящей загруженной shader pair;
`AvailableTextureBytes` подключён к настоящей image-capable texture arena.
CaptureState/restore подключены к настоящему native state store с удержанием
texture/VB/IB bindings. Следующая известная программная граница —
`SwitchWindow::Show(Normal)`, вызываемый из оригинального `CGame::Init`.
Switch runtime, включая вызов новых caps, **NOT RUN**.
[Текущее состояние, результаты и точная следующая граница](../../reports/matrixgame-e2e521-state.md).

Продолжение cascade: прежние 209 alpha/null случаев разобраны; 1476 сравнений
с D3D9 и столько же с тем же GLSL на Windows GPU прошли без расхождений.
Подключены FVF, directional lighting/TCI и native map/VO draw routing;
оригинальный Init/frame ELF слинкован. Native GPU draw ещё не исполнялся.
[Результаты и оставшийся контракт](../../reports/matrixgame-e2e521-cascade.md).

Texture residency: реализованы budget по реальному backing, original level
upload/locks, registered native texture bindings и удержание image versions
до завершения кадра. Host sanitizers, ARM64/QEMU и Windows CPU проверки прошли;
SDK original Init/frame closure слинкован. Native allocation/upload/sampling
и карта на Switch **NOT RUN**.
[Текущая граница и доказательства](../../reports/matrixgame-e2e521-residency.md).

Native state: ASan/UBSan, ARM64/QEMU и Windows проверили повторный restore
без allocation, ошибки Capture/COW и lifetime snapshots/resources. SDK original
Init/frame слинкован; два Windows Init/frame/Deinit с новым staging object прошли
с прежними снимками. Native Capture/restore и карта на Switch **NOT RUN**.
[Отчёт state gate](../../reports/matrixgame-e2e521-state.md).

## Подтверждённый Windows reference

E2E-5.20: **WINDOWS HAL RUNTIME PASS** для двух полных циклов оригинального
`CGame::Init → CFormMatrixGame::Draw → readback → CGame::Deinit`.
Та же карта 276×285, группы 28×29; реальные client/viewport/color/depth 800×600.
Каждый кадр дал 1008 tracked SDK draws (1006 indexed), 111812 primitives и
154038 RGB-цветов в framebuffer. Снимки сохранены в `build/matrixgame/e2e520/windows`.
Проверены настоящий resize/Reset, DEFAULT-resource refusal/retry, восстановление
окна/gamma/backbuffer/viewport и повторный вход. Большой движок повторно не
пересобирался: адресная сборка использует проверенные прежние библиотеки.

[Отчёт и доказательства E2E-5.20](../../reports/matrixgame-e2e520-first-frame.md),
[минимальные native providers Switch](../../docs/matrixgame-native-providers.md).
Полный Switch порт остаётся **PARTIAL**: hardware NOT RUN, исправление GPU
alignment аппаратно не подтверждено, игра/бой/возврат хозяину ещё не приняты.
P0 основной игры, ENOENT и hangs остаются OPEN; основная NRO не менялась.

## Исторический срез E2E-5.19

[Полный план подсистем и рубежей Switch](../../docs/matrixgame-readiness-plan.md).
Исходная Windows-версия уже существует; Windows runtime ниже — контроль
изменений при переносе, без отдельной цели выпуска Windows-продукта.

E2E-5.19 остаётся **OFFLINE PARTIAL**. В общий native bootstrap включены полные
оригинальные модули terrain/water, skin manager, effects/billboard, map groups,
static/map objects, minimap и hints. На host ASan/UBSan и ARM64/QEMU исполнены
доступные CPU/staging пути, владение и повторный вход; devkitA64 — compile/link.
Существующие sanitizer exclusions перечислены в evidence; полного покрытия
всего движка эти результаты не означают.

На настоящем Windows D3D9 HAL проверены original CTexture solid/bitmap creation,
loss/reset notifications с сохранностью mip pixels, offscreen target/depth и
настоящий GetRenderTargetData. Физический Device::Reset и полный игровой GPU
путь не проверены. MSVC compile отдельных полных модулей отделён от runtime.

Исправлены доказанные ошибки владения: repeated skin Clear UAF, terrain
double-free и потеря caller-owned texture при GPU refusal в Hint::Build.
Оригинальный ShadowStencil строит volume реальной Terron.vo frame0:1470 vertices/
4572 indices. Host и ARM64/QEMU проверили оба invert, независимый geometry oracle,
staging bytes, кэш и освобождение/повторное создание буферов. GPU draw не выполнялся.
Оригинальные progress bars включены в общий bootstrap: cache texture refs,
clones, destructor и повторный вход проверены с активными assertions.
Полный ShadowProj owner включён; доказанная утечка при повторном Prepare исправлена
с сохранением раннего создания пулов, необходимого ReadGeometry.
Полный shadow manager и original VO shadow basis включены; расчёт через настоящий
animator проверен независимым scalar oracle на host/ARM64. Terrain projection
и GPU texture generation ещё не выполнялись.
Полный CGame::Init теперь линкуется. Его оригинальный начальный участок реально
выполнен на host ASan/UBSan и ARM64/QEMU с настоящим robots.pkg и CFG: statics,
heap, конфигурация и cache. Оригинальный Deinit и повторный вход
проверены для отказов открытия пакета и подключения устройства.
Успешный возврат Init, RunGameLoop и бой **NOT EXECUTED**. Загруженный CPU-мир
впоследствии подтверждён на Windows HAL, как описано ниже.
[Историческая CPU-граница](../../reports/matrixgame-e2e519-original-init.md).

Полный Windows x86 кандидат теперь линкуется с оригинальными L3GRun, Path effect
и обеими функциями видимости карты. Отдельная цель `matrixgame-windows-game`
создаёт настоящее HAL-устройство и вызывает полный CGame::Init. Оригинальный
CSkinManager::GetSkin подключён через явное заимствование с invalidation до free.
RobotPreload/storage Load/PrepareMap реально завершились: карта 276×285,
группы 28×29, девять VO с материалами менеджера. Два входа остановились на
следующем вызове CGame::ApplyVideoParams → Window::ResizeOuter и чисто
освободили ресурсы с восстановлением gamma/device/timer state.
Первый кадр/цикл/бой не выполнялись; E2E-5.19 остаётся PARTIAL.
[Path и полная линковка](../../reports/matrixgame-e2e519-path-full-windows.md),
[карта, ownership и текущая граница](../../reports/matrixgame-e2e519-map-loaded.md).
Оригинальный Ramka подключён;
его рамки и сохранность остальных пикселей проверены на настоящем D3D9 HAL.
[Результаты и точные оставшиеся связи](../../reports/matrixgame-e2e519-ramka.md).

Актуальные подробности: [общий bootstrap](../../reports/matrixgame-e2e519-engine-bootstrap.md),
[текстуры](../../reports/matrixgame-e2e519-unmanaged-texture.md),
[миникарта](../../reports/matrixgame-e2e519-minimap.md),
[hints](../../reports/matrixgame-e2e519-hint.md),
[map objects](../../reports/matrixgame-e2e519-map-object.md),
[shadow stencil](../../reports/matrixgame-e2e519-shadow-stencil.md),
[progress bars](../../reports/matrixgame-e2e519-progress-bar.md),
[projected-shadow owner](../../reports/matrixgame-e2e519-shadow-proj.md),
[полный shadow manager и актуальные блокеры](../../reports/matrixgame-e2e519-shadow-manager.md).
Основная NRO и оба прежних аппаратных комплекта неизменны; MatrixGame в неё
не включён. Switch/deko3d runtime остаётся HARDWARE PENDING.

## Предыдущий снимок интеграции на 23.10.2026

Далее сохранены результаты и ограничения предыдущих срезов. Более поздние
подтверждения SDK texture/offscreen runtime приведены выше и в новых отчётах.

E2E-5.19: единый bootstrap исполняет оригинальные CMatrixConfig::SetDefaults/Clear,
проверяет владение ресурсами и повторный вход: host ASan/UBSan и ARM64/QEMU PASS.
Теперь из полной original TU исполняется Release `static_init`: CMain/Base,
VO/shadow/form и game static initialization перед созданием game heap/cache.
54 исходных определения данных перенесены в общую TU с прежними типами/значениями
effective sources; stale EXITLOOP, отказ при живой чужой форме и reentry проверены.
В тот же bootstrap включена полная оригинальная MatrixLoadProgress.cpp:
исполнены constructor, SetCurLP/SetCurLPPos и исходные веса 70/300/150/30.
Callback проверен через RangersInterface fixture; настоящая UI хозяина не запускалась.
Destructor снимает только собственный g_LoadProgress: проверены stack unwind,
чужой publisher, cleanup и повторный вход под ASan/UBSan и ARM64/QEMU.
В общий owner также включены 14 исходных managed texture методов. На host/QEMU
исполнены настоящий CTextureManaged, ParseFlags, Load/Init, чтение файла и
bitmap-prefix до DecodeTexture/CreateTexture Unsupported. Registry, временная
текстура, отказ загрузки, cleanup/reentry проверены. Это selected methods,
не полная Texture.cpp. Две texture RTTI зависимости закрыты настоящими методами.
Создание SDK-текстуры и GPU parity ещё NOT RUN.
Полная оригинальная MatrixGame.cpp перешла COMPILE_FAIL → COMPILE_PASS и входит
в bootstrap вместо выбранного GameVideoNative.cpp. Host/QEMU вызывают её
ApplyVideoParams и проверяют отказ первой операции без устройства, cleanup/reentry.
devkitA64 compile/link PASS; Init/Run/map и физический GPU draw ещё не выполнялись.
Полная оригинальная MatrixConfig.cpp также компилируется и включена в bootstrap.
ApplySettings исполняется; ReadParams на настоящем pinned data.txt разбирает
Config и пять Cursors, затем останавливается на обязательном gamma/device call.
Host ASan/UBSan и ARM64/QEMU подтверждают реальные ресурсы, retry и cleanup.

Legacy L3GInitAsDLL/L3GDeinit теперь определены через тот же NativeInitRuntime.
Зарегистрированные providers должны подтвердить реальные SDK identities;
без SDK проверены явный отказ, repeated deinit и сохранность CPU/cache/data.
Legacy flags/window/module/configured dimensions ссылаются на общий platform state.
Положительный SDK runtime нового legacy entry пока NOT RUN.

Полная MatrixRenderPipeline.cpp теперь включена в общий bootstrap всех платформ.
Host ASan/UBSan и ARM64/QEMU реально входят в оригинальный constructor до первой
caps операции: без устройства получен Unsupported, HNew unwind/retry проверен.
Constructor ещё не завершался успешно; выбор callback table и SDK state readback
остаются NOT RUN. RTTI CMatrixMapObject относился к двум неиспользуемым object
callbacks: их полные тела сохранены с внутренним linkage. Класс не объявляется
перенесённым; действующие water/terrain callbacks и проверки UBSan сохранены.
Состояние SDK расширено для FVF/declaration, texture stages и матриц; новые
проверки реального SDK readback компилируются, но остаются NOT RUN.

В общий bootstrap добавлен prerequisite карты: исходный SetMaxCameraDistance и
настоящий CMatrixCamera constructor/destructor с исходной проекцией и LerpAng/LerpDist.
Host ASan/UBSan/leaks и ARM64/QEMU PASS: некорректная конфигурация, duplicate owner,
освобождение и повторный вход. Это выбранные методы MatrixCamera.cpp, не полная TU;
карта не создавалась, активный autofly не исполнялся. devkitA64 compile/link PASS.

Текущая Windows x86 сборка полного объекта — **LINK_BLOCKED: 32 метода Init/Deinit/static_init**
после закрытия настоящего SetMaxCameraDistance (было 33). Windows x64 в этом
адресном шаге не повторялась; последняя проверенная граница — 33.
Это временная регрессия bootstrap после включения полной
TU; новые WinMM/gamma runtime-проверки NOT RUN. Полный legacy SDK context, карта и
reset-safe presentation lifecycle остаются незамкнутыми.
Полный Init ещё нельзя вызывать поверх уже живого native owner: требуется
согласовать его повторные static_init/heap/cache/data действия с одним lifecycle.

В предыдущем Windows x86 срезе подтверждены настоящие DLL/window/caps calls,
sampler/S3D_Default и полная DeviceState.cpp с восстановлением 207 state values.
Effect/map buffers используют существующий native staging context; это не GPU upload.
Полные 3G/Texture/Camera declarations компилируются, SDK compile/link PASS.
Там же исправлен memset живого std::wstring в исходном cursor constructor;
на Windows настоящие SetCursor/GetCursor подтверждают Clear/detach/reentry restore.
Отдельный game heap принадлежит тому же owner; host/QEMU проверяют безопасный
cursor-prefix Unsupported, а не положительную работу системного курсора.
Предыдущий выбранный CGame::ApplyVideoParams выполнял настоящие SDK-запросы
параметров устройства, режима адаптера и размеров окна; оконная/полноэкранная
ветви останавливаются до изменения окна с явным Unsupported. Отказ, rollback
общих параметров и повторный вызов проверены на Windows NULLREF.
Timer begin/end теперь используют lease общего platform state с настоящим WinMM
provider на Windows и явным Unsupported без него. Его положительный Windows
runtime остаётся NOT RUN до восстановления полной компоновки.
GPU/Switch HARDWARE_PENDING; production NRO не менялась.
[Актуальная граница bootstrap и evidence](../../reports/matrixgame-e2e519-engine-bootstrap.md).

Предыдущий срез: исходный frame/timing-путь CVectorObjectAnim подключён к skinned Draw.
Явный no-billboard вариант сохраняет Takt/NextFrame/BeforeDraw/Draw; проверен
реальный цикл Terron из 41 кадра, 4100 мс, с выдачей четырёх draw-групп.
Host ASan/UBSan и ARM64/QEMU PASS, SDK link PASS; GPU HARDWARE_PENDING.
Это не полный animator с lights/shadows и не запуск CGame::Init.
[Анимация: выполненные методы и граница](../../reports/matrixgame-native-animation-20261022.md).

Предыдущий срез: исполняются оригинальные skinned LoadSpecial → BeforeDraw → Draw через
настоящую таблицу SSkin callbacks и native indexed submission. Host ASan/UBSan
и ARM64/QEMU PASS, включая частичный отказ второго материала и bad_alloc.
SDK link с настоящим deko draw PASS; GPU execution HARDWARE_PENDING.
Поддерживается native ordinal/base pass, полный CGame::Init ещё не запущен.
[SSkin callbacks: методы, ownership и граница](../../reports/matrixgame-native-callbacks-20261022.md).

Предыдущий шаг: перенесены исходный разбор skin resources и UV lifecycle Takt,
подключена загрузка текстур по именам поверхностей VO. Host ASan/UBSan и
ARM64/QEMU PASS, включая отказы ресурсов/аллокации и очистку. SDK link PASS;
GPU execution HARDWARE_PENDING. Render path пока ordinal single-pass, без
полных SSkin callbacks, side/gloss/mask effects и CGame::Init.
[Skin resources: новый срез и граница](../../reports/matrixgame-native-skin-20261022.md).

Продолжение E2E-5.18: кэш и оригинальный VO теперь соединены с подготовкой
кадра и реальным deko draw через общий owning lifecycle. Новый сценарий с двумя
объектами в общих буферах прошёл host ASan/UBSan и ARM64/QEMU. SDK ELF включает
создание устройства, загрузку текстур и draw; GPU entry offline не вызывался.
Это явные single-pass материалы, без полного CSkinManager и CGame::Init.
[Новая граница и оставшиеся блокеры](../../reports/matrixgame-native-frame-20261022.md).

Обновление 22.10, E2E-5.18: полный release Cache.cpp перенесён на явные portable
factories; compile inventory — 14 PASS / 92 FAIL из того же набора 106 units.
Новый Init/cache/CPU-3G-prefix → resource load → Deinit/reentry прошёл host
ASan/UBSan и ARM64/QEMU, включая два настоящих calloc failure. SDK связал
Cache/material lease с настоящим deko upload, GPU execution PENDING.
Managed Unload сохраняет storage до уничтожения; default освобождает его сразу.
Полные L3GInitAsDLL/CGame Init/Run не выполнялись: первый compile blocker —
VectorObject.hpp/d3d9.h, следующий runtime contract — platform/device binding.
[Отчёт и точная граница](../../reports/matrixgame-e2e518-native-init.md).

Ниже — предыдущая граница E2E-5.17:

Перенос остаётся частичным. Реальные CPU-компоненты MatrixLib, ресурсная
цепочка, навигация, Base/Form lifecycle и BigVB/BigIB проверяются отдельно
от полной игры. Новый шаг E2E-5.17 — явный CPU-срез исходного CVectorObject:
StaticInit → конструктор → Load/LoadSpecial(OLF_NO_TEX) → обход вершин,
анимаций/матриц и GetBound → Unload/повторная загрузка → деструктор.
На трёх настоящих моделях проверены 208 кадров за два lifecycle-цикла,
ASan/UBSan и ARM64/QEMU PASS; devkitA64 ELF скомпонован без undefined strong
symbols, на Switch не запускался. Найден и исправлен в CPU overlay null shared
buffer при повторной загрузке. Полный CGame Init/Run блокируется cache/material
и L3G device lifecycle. Предыдущий CList и его ограничение Insert не менялись.

- [Сводка MatrixGame и открытые барьеры](../../reports/matrixgame-e2e515-status.md)
- [E2E-5.17: оригинальный CVectorObject CPU runtime и следующий blocker](../../reports/matrixgame-e2e517-engine-slice.md)
- [Вечерний тест основной игры и отдельного GPU smoke](../../docs/archive/integration/e2e517-evening-switch-check.md)
- [BigVB/BigIB: CPU staging и отдельный deko adapter](../../reports/matrixgame-e2e515-buffers.md)
- [CList: выполненные проверки и ограничения](../../reports/matrixgame-e2e5161-list.md)
- [CPU-библиотека и команды сборки](native-core/README.md)
- [Отдельный deko3d smoke test](deko/README.md)

MatrixGame не входит в основную NRO E2E-5.16. Полный CGame Init/Run,
графический backend и возврат результата боя в кампанию остаются открытыми.
Компиляция ARM64, QEMU и GPU smoke test не подтверждают планетарный бой.

## Отдельная Windows x86 проверка

Switch backend и возврат результата боя в кампанию ещё не реализованы.
Pinned submodule не редактируется. Адресная адаптация головы находится в
`patches/ai-head-module-type.patch`; первоисточник — murgesku/MatrixGame,
commit 06e4d327a050490eb7f52213c5fcfa7479464394.

`tests/probe_matrixgame_ai_templates_x86.cpp` вызывает настоящий CGame::Init,
создаёт D3D device/карту, читает реальную конфигурацию и проверяет загруженные
AI-шаблоны, тип/цену головы и общую стоимость ресурсов. Затем освобождает движок.
Проба требует рабочий Windows desktop и D3D9; headless CI, ARM64/QEMU и layout-only
ABI checks не заменяют её. Она не выполняет L3GRun, не имитирует победу и не
проверяет возврат результата в Space Rangers.

## Подготовка исходников

PowerShell из корня изолированного checkout. Нужны MSVC 2022 x86, Windows SDK,
CMake >=3.24 и DirectX June 2010 SDK Include/Lib/x86. SDK установщик запускать
не требуется: допустим отдельный локально извлечённый SDK.

```powershell
$gitExe = 'C:\Program Files\Git\cmd\git.exe'
$matrixPin = '218115a72fa9c5d43269f4ca84a8596a0bcb82f1'
if ((& $gitExe -C upstream/matrixgame rev-parse HEAD) -ne $matrixPin) { throw 'Wrong MatrixGame pin' }
if (& $gitExe -C upstream/matrixgame status --porcelain) { throw 'Pinned MatrixGame is dirty' }
$matrixSource = Join-Path (Get-Location) 'build/matrixgame/head-fixed-source'
$matrixArchive = Join-Path (Get-Location) 'build/matrixgame/head-fixed-source.zip'
if ((Test-Path -LiteralPath $matrixSource) -or (Test-Path -LiteralPath $matrixArchive)) { throw 'Choose fresh staging paths' }
New-Item -ItemType Directory -Path (Split-Path $matrixSource) -Force | Out-Null
& $gitExe -C upstream/matrixgame archive --format=zip "--output=$matrixArchive" $matrixPin
if ($LASTEXITCODE) { throw 'Archive failed' }
Expand-Archive -LiteralPath $matrixArchive -DestinationPath $matrixSource
& $gitExe apply --check --ignore-space-change --directory=build/matrixgame/head-fixed-source port/matrixgame/patches/ai-head-module-type.patch
if ($LASTEXITCODE) { throw 'Patch check failed' }
& $gitExe apply --ignore-space-change --directory=build/matrixgame/head-fixed-source port/matrixgame/patches/ai-head-module-type.patch
if ($LASTEXITCODE) { throw 'Patch failed' }
```

## Сборка и запуск

Используйте короткий build path: старые MSBuild FileTracker операции не поддерживают
слишком длинные пути вложенных ExternalProject/TryCompile (FTK1011).

Укажите свой SDK Include. Поддерживаемый wrapper — `native-probe/CMakeLists.txt`.
Зависимости zlib/libpng использует pinned MatrixGame CMake; при первом configure/build
он обращается к их upstream репозиториям. Частные игровые ресурсы туда не передаются.

```powershell
$dxInclude = Join-Path (Get-Location) 'build/matrixgame/directx-sdk/DXSDK/Include'
cmake -S port/matrixgame/native-probe -B build/mg-native -G 'Visual Studio 17 2022' -A Win32 "-DMATRIXGAME_SOURCE_DIR=$matrixSource" "-DDIRECTX9_INCLUDE_DIRS=$dxInclude"
if ($LASTEXITCODE) { throw 'Configure failed' }
cmake --build build/mg-native --config Release --target matrixgame-ai-template-probe --parallel 3
if ($LASTEXITCODE) { throw 'Build failed' }
$matrixProbe = Join-Path (Get-Location) 'build/mg-native/Release/matrixgame-ai-template-probe.exe'
$matrixRuntime = Join-Path (Get-Location) 'build/matrixgame/native-runtime'
$originalGame = 'D:\repos\space_rangers_hd_a_war_apart_port\windows\Space Rangers HD A War Apart'
if (Test-Path -LiteralPath $matrixRuntime) { throw 'Use a fresh runtime directory' }
New-Item -ItemType Directory -Path "$matrixRuntime/DATA" -Force | Out-Null
Copy-Item -LiteralPath "$matrixSource/MatrixGame/CFG" -Destination "$matrixRuntime/CFG" -Recurse
Copy-Item -LiteralPath "$originalGame/DATA/robots.pkg" -Destination "$matrixRuntime/DATA/robots.pkg"
Push-Location $matrixRuntime
try {
    # Python waits for the legacy WINDOWS-subsystem executable and captures its exit code.
    py -3 -c "import subprocess,sys; p=subprocess.run([sys.argv[1]],capture_output=True); sys.stdout.buffer.write(p.stdout); sys.stderr.buffer.write(p.stderr); sys.exit(p.returncode)" $matrixProbe
    if ($LASTEXITCODE) { throw 'Native AI template verification failed' }
} finally { Pop-Location }
```

Ожидается ненулевое число templates/with_head и нули invalid_types, invalid_prices,
invalid_totals. Exit 0 означает только указанную область проверки. Проверка без
head patch обязана завершиться ненулевым кодом. Исторические результаты/хеши,
GUI-сценарий настоящего боя и ограничения: `reports/matrixgame-20261018.md`.

CFG, robots.pkg, SDK, DLL/EXE и screenshots остаются в ignored build. Они не входят
в публичные артефакты. Исходные GPL headers/NOTICE сохраняются.

## MG-2: нативный callback adapter

`native/rangers_bridge.hpp` не включает Win32/D3D9/MatrixGameDll.hpp. Реализация
вызывает все 16 родных `Robot::TRobotCallbacks` через их реальные типы. В sound/image ID
хранятся отдельные порядковые номера, а указатели остаются у владельца. ID не повторяются
между экземплярами или после Reset; неизвестный/освобождённый ID отвергается.
UTF-16 views копируются в изменяемые NUL-terminated временные строки; embedded NUL
отвергается. Pixels заимствованы до FreeText/Reset/destructor. Game services и код
callbacks должны пережить bridge. Release callbacks должны завершаться без исключений,
как подразумевает исходный lifecycle. Этот адаптер не диспетчеризует callbacks на UI thread:
будущий backend обязан соблюдать threading contract основной игры.

Настройки переносятся по полям, включая borrowed legacy graphics pointers без усечения;
это не Direct3D backend Switch. Шесть полей статистики сохраняют signed time. Адаптер
не создаёт результат win/loss, не загружает DLL и пока не подключён к engine Run/кампании.
MG-2 остаётся PARTIAL; MG-3…MG-5 открыты. NRO стабилизации 3772031 этот код не содержит.

Локальная воспроизводимая проверка без закрытых ресурсов (Linux):

```sh
cmake -S port/matrixgame/native -B build/mg-bridge-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBRIDGE_SANITIZER=address
cmake --build build/mg-bridge-asan --parallel 2
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 ctest --test-dir build/mg-bridge-asan --output-on-failure
cmake -S port/matrixgame/native -B build/mg-bridge-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBRIDGE_SANITIZER=thread
cmake --build build/mg-bridge-tsan --parallel 2
TSAN_OPTIONS=halt_on_error=1 ctest --test-dir build/mg-bridge-tsan --output-on-failure
```

Тест использует настоящие объявления game callbacks с контролируемыми producers.
Он проверяет ownership/forwarding, 800 конкурентных sound cycles, stale/foreign IDs,
Unicode, частичный RenderText failure и поля settings/statistics. Это не реальный бой,
не работа main-game audio/text renderer и не проверка GPU/физической Switch.

## MG-3: GPU geometry prototype

Первый deko3d pass описан в [deko/README.md](deko/README.md).
Offline shaders и ARM64 ELF link/audit проверены; GPU main не выполнялся,
NRO не выпускалась. Это не полный renderer или планетарный бой.

## Нативный engine API и полная компиляция

`native/engine_callbacks.hpp` соединяет настоящую таблицу `SMGDRangersInterface`
с `RangersBridge`. Все 16 slots сохраняют исходные типы; sound/image IDs остаются
32-битными порядковыми номерами, pixels и borrowed handles сохраняют указатели.
Контекст удерживается до возврата каждого вызова. Подключать таблицу следует при
остановленном engine; game services должны пережить выполняющиеся callbacks.
UI thread dispatch здесь не выполняется. ARM64 contract:
`bash tools/matrixgame_engine_api_arm64.sh`.

`native-engine/CMakeLists.txt` подготавливает копию полного pinned source tree.
Для проверки оставшихся зависимостей явно собирайте target `matrixgame-native-engine`.
По состоянию на 18.10.2026 этот target **не компилируется**: `VectorObject.hpp`
всё ещё требует `d3d9.h`. Успех default CPU targets не подтверждает сборку движка.
Подробности, SDK ELF provenance и границы проверок:
[отчёт engine API](../../reports/matrixgame-native-engine-api-20261018.md).
