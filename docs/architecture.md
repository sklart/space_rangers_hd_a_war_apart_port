# Архитектура порта

Точка входа сборки из исходников — `port/switch/app/main.cpp`. Она проверяет режим запуска и доступность HID, выбирает профиль, подготавливает файловые пути и открывает журналы. Модуль `original_game.cpp` держит дисплей, окно, устройство deko3d и привязку MatrixGame на протяжении всего вызова `Rangers::ProgramMain`. Установка MatrixGame проходит через оригинальный вызов `Robot::InitializeRobotRuntime`.

Кампания, аркада и квесты выполняются оригинальным Rangers. При переходе в бой тот же владелец Switch-окна передаёт управление MatrixGame. Общий адаптер HID снимает состояние стиков, кнопок и сенсорного экрана. Кампания воспроизводит историю контроллера и отслеживает владельца ввода, MatrixGame отдельно обслуживает жесты и позднее обновление прицела.

Эффекты и музыка MatrixGame вызывают оригинальные звуковые операции через `MakeRangersHostCallbacks`. Общий SDL-выход микширует эффекты и потоки; закрытие устройства дожидается завершения callback перед освобождением PCM-буферов.

Хранилище отделяет ресурсы от записываемых файлов и тестовых профилей. Для Release исходные вызовы к `config/Save` сопоставляются с `save/`. Перенос старых настроек и сохранений запускается явно. [Развёртывание](DEPLOYMENT.md)

Исторический альтернативный экранный цикл остаётся доступен предыдущим сборочным сценариям. Работа по объединению жизненного цикла, диагностике и переносу архивов продолжается. [Ход консолидации](../reports/switch-consolidation.ru.md)

## Границы совместимости

`port/switch/` is exclusively **Space Rangers HD: A War Apart**. Its application identifier, NRO target, save/log root and variables use `SpaceRangersHDAWarApart` / `space-rangers-hd-a-war-apart`; a future Space Rangers 1 port must use a separate sibling, never `rangers` as a shared writable root.

Planned boundaries: game code → platform common interfaces → Switch SDL2/libnx implementations. Interfaces cover GameRoot/resource paths, user data, time, threads/events, input pointer emulation, audio, window/presentation, logging and dynamic-library replacement. Fixed-width serialized values remain `uint32_t`/`int32_t`; runtime addresses use `uintptr_t`/`intptr_t`.
