# Патч runtime Rangers для Switch

`win32.patch` подключает адаптер импорта Win32 и резерв памяти порта из `port/switch/platform/`. Манифест фиксирует ревизию Rangers, четыре заголовка runtime и контрольную сумму изменённого `windows.hpp`.

Для проверки запустите `python tools/prepare_rangers_sources.py --runtime-output build/checks/rangers-runtime/source`. [Сборка](../../docs/BUILDING.md)
