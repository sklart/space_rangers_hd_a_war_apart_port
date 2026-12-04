# Сборка из исходников

## Nintendo Switch

Для сборки нужны Python 3.11 или новее, CMake 3.20+, Ninja, devkitPro с devkitA64 и portlibs Switch, а также закреплённые подмодули из `.gitmodules`. Сборщик ищет SDK по `DEVKITPRO`, затем в стандартном каталоге системы. Явный путь задаётся через `--sdk`. Если CMake и Ninja недоступны через PATH, укажите абсолютные пути в `--cmake` и `--ninja`.

MatrixGame использует пять файлов шрифтов. Их можно заново получить на Windows с MSVC x86, D3D9, установленными MS Sans Serif и Verdana и извлечённым пакетом `Microsoft.DXSDK.D3DX` 9.29.952.8. Шрифт `Rangers.ttf` берётся из закреплённого подмодуля MatrixGame.

```powershell
python tools/export_switch_fonts.py --d3dx-root path/to/extracted/D3DX --output build/assets/switch-fonts
```

Команда создаёт `original-font.bin` и `text/font0.bin`–`text/font3.bin` в новом каталоге и сохраняет SHA-256 входов и результатов в `manifest.json`. Эти файлы можно использовать повторно. Компилятор заново собирает из них секции ELF.

Контрольные SHA-256 входов, использованных при сверке:

| Файл | SHA-256 |
|---|---|
| `original-font.bin` | `70f87b96e2e26605fb97a7618f2bad38cc20ce7dc41f319c29ca95e0dec48dac` |
| `font0.bin` | `fd94410cca0c9133f98444b8d3f6a11c24ac85bc2384d069982427efb55bdabc` |
| `font1.bin` | `05e523df19447ea2681599d4724213f8375b2943adbbf48e30dc635c9e5bb7ea` |
| `font2.bin` | `b091a874cc4d1a35298f507c6e328f155698a25a616cf1af55e812fd1599c475` |
| `font3.bin` | `4bb653fb2d14f2729aa1705c5f6ef2b722aa4fe95f7b686bf3465fa05283d9ad` |

```powershell
python tools/build.py --target switch --profile release --sdk C:/devkitPro `
  --debug-font build/assets/switch-fonts/original-font.bin --text-fonts build/assets/switch-fonts/text `
  --build-dir build/switch/release --jobs 6
```

Сборка сохраняет карту эффективных исходников, протокол компиляции и состав архива Rangers в подкаталоге `rangers/`. CMake компилирует точку входа из `port/switch/app/` и MatrixGame, затем линкует ELF в `engine/`. Результат и контрольные суммы записываются в `source-build.json`. Повтор той же команды использует актуальные объекты.

Штатная команда передаёт сборку объектов Rangers модулю `tools/build_switch_rangers.py`. Состав платформенных единиц перечислен в этом модуле. Варианты экспериментальной сборки и отдельные диагностические ELF обслуживает архивная утилита.

Сборщики Rangers для Switch и Linux одинаково проверяют зависимости GCC. Для повторного использования объекта в списке зависимостей должен присутствовать выбранный исходник, а сам объект должен быть актуален относительно заголовков и настроек компиляции. При перекомпиляции рабочая пара объекта и файла зависимостей заменяется после успешного выхода компилятора. Если процесс остановится между публикацией этих файлов, следующий запуск заново соберёт единицу трансляции.

Штатная сборка применяет проверяемые патчи Rangers, runtime, движка MatrixGame, MatrixLib Core и OKGF. Подготовка сверяет закреплённые ревизии, хеши до и после изменений и состав файлов. Компилируемые копии лежат в `rangers/source-overlay/`, `rangers/runtime-preparation/source/`, `engine/prepared-engine/`, `engine/core/prepared-source/` и `rangers/okgf-preparation/source/`. Фактические входы Rangers перечисляет `rangers/effective-source-map.json`, а единицы CMake и параметры их компиляции — `engine/compile_commands.json`. [Патчи Rangers](../patches/rangers/README.md) · [Патчи MatrixGame](../patches/matrixgame/README.md) · [Патч OKGF](../patches/okgf/README.md)

Цель `make -C port/switch switch` вызывает тот же сборщик. Укажите `SWITCH_DEBUG_FONT`, `SWITCH_TEXT_FONTS` и, при необходимости, `SWITCH_PROFILE` и `SWITCH_VERSION`. Относительные пути к ресурсам отсчитываются от корня репозитория.

ELF имеет постоянное имя `space-rangers-hd.elf`. Release использует текущий набор оптимизаций. Debug собирается с отладочными настройками. Benchmark по умолчанию использует рендер Release и читает `profiles/testing/gpu-baseline.txt` при запуске. Строка `reference` включает фактическую маску v43 после применения 24-битного ограничения. Первый символ `1` выбирает контрольный набор v62. Release пишет журналы в `logs/`, Debug и Benchmark — в `profiles/testing/logs/`. [Развёртывание и перенос сохранений](DEPLOYMENT.md) · [Сравнение профилей](PERFORMANCE.md)

Штатные профили Switch исключают старый фоновый регистратор кампании и аркады на этапе компиляции. Release также исключает таймеры хода и выборку при генерации галактики. Benchmark и Debug пишут эти показатели в общий журнал категории `PERFORMANCE`. Benchmark дополнительно собирает метрики MatrixGame через профилировщик рендерера. Хостовая кампания сохраняет поток диагностики и отдельный управляющий журнал для автоматических сценариев.

Debug дополнительно журналирует время загрузки отдельных ресурсов, статистику кэша проекций в аркаде и снимки кучи. Эти замеры исключены из Release и Benchmark. Все три профиля журналируют ошибки загрузки ресурсов и результат освобождения кэша после сбоя выделения памяти.

Событие `galaxy_generation` в категории `RANGERS` фиксирует запуск, переходы между этапами, их длительность, завершение и ошибки создания галактики.

Release и Benchmark записывают итог проверки ссылок сохранения и подробности обнаруженных ошибок. Debug и хостовая кампания дополнительно записывают все проверенные записи.

Контрольная упаковка проверяет ELF, встроенную иконку, версию NACP, путь вызова оригинального `ProgramMain` до установки Robot и совпадение Build ID в ELF и NRO. Идентификатор также читается приложением для стартового журнала. Дополнительный диагностический пакет размещайте в каталоге сборки.

```powershell
python tools/package.py --target switch --build build/switch/release/source-build.json `
  --output build/switch/verification-package
```

Новый путь находится на этапе сверки с контрольной сборкой v63. [Состояние и контрольные точки](../reports/switch-consolidation.ru.md)

## Linux и WSL

Нужны Python 3.11+, GCC, CMake, binutils и библиотеки разработки SDL2, Zlib, PNG, JPEG, Vorbis и Ogg. Инициализируйте подмодули `upstream/cpp` и `upstream/okgf`.

```sh
python3 tools/build.py --target host --profile debug
python3 tools/build.py --target host --profile release
```

Сборщик кампании проверяет закреплённые версии и применяет те же патчи Rangers, runtime и OKGF. Он создаёт хостовый ELF `original-game-host`, библиотеку `okgf/libokgf.so` и отчёт `report.json` в `build/host/<профиль>/`. SDK Switch, готовые бинарники и игровые архивы для компиляции не требуются. Для запуска кампании нужны локальные игровые ресурсы. Проверки MatrixGame на хосте собираются собственными тестовыми целями. [Проверки](TESTING.md)

Параметр `--source-build build/switch/release/source-build.json` задаёт отдельный режим проверки. В нём сборщик компилирует точные исходники и заголовки из выбранной карты Switch с Linux-адаптерами. Для одновременного хранения обоих вариантов укажите разные каталоги через `--build-dir`.

## Windows x64 HostView

Нужны Python 3.11+, Git, MSVC x64 с Windows SDK, CMake и Ninja. Visual Studio обнаруживается через `vswhere` либо `VSINSTALLDIR`. Инициализируйте подмодули `upstream/cpp`, `upstream/matrixgame` и `upstream/okgf` на ревизиях из основного репозитория.

```powershell
& .\tools\hostview.ps1 build --backend windows --jobs 2 --deps-root 'D:\Dependencies\Rangers'
```

`--deps-root` указывает на дерево зависимостей Windows D3D9, которое использует и команда `battle-build`. Сборка проверяет заголовки и библиотеки SDL 2.30.11, D3DX9 из Microsoft DirectX SDK, Vorbis и Ogg, libpng 1.6.48, libjpeg-turbo 3.1.0 и zlib 1.3.2. Диагностика неполного дерева перечисляет требуемые относительные пути. Игровые ресурсы нужны на этапе запуска.

Архивы Ogg 1.3.5, Vorbis 1.3.7 и Vorbisfile для HostView собираются с тем же `/MT`, что и EXE. Для подготовки из локального дерева исходников используется `python -B tools/matrixgame_reference_audio_build.py`. Для замены ранее подготовленных библиотек сначала соберите новый набор с `--output` в отдельном каталоге под `build/`, затем подставьте его заголовки и архивы в `audio-libs/prefix` дерева зависимостей. В командах Ninja проверьте `/MT`, а в выводе `dumpbin /directives` для всех трёх архивов — `/DEFAULTLIB:LIBCMT`.

Сборщик формирует `source-plan.json` из общего источника патчей Rangers и runtime, собирает OKGF, MatrixLib и MatrixGame, компилирует Windows x64 и сохраняет SHA-256 входов, EXE, DLL и Build ID в `build/hostview/windows/report.json`. Независимая подготовка исходников не запускает GCC и не читает Linux ELF. При повторном запуске Ninja проверяет свою часть графа, MSVC использует список фактически прочитанных заголовков. Подпроцессы сборки запускаются последовательно при пониженном приоритете, с одним или двумя заданиями компиляции.

При подготовке Windows-копии `Robot.cpp` сборщик проверяет точки установки платформенного интерфейса MatrixGame и выбора оконного режима. Тот же EXE содержит вход в кампанию, цикл боя и D3D9-вывод.
