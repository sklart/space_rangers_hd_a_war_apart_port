# Патчи MatrixLib Core для Switch

Штатная сборка готовит плоский набор единиц компиляции и заголовков в `engine/core/prepared-source/`. Манифест сопоставляет файлам пути в закреплённом подмодуле MatrixGame и во включённой копии DirectXTex BC. Подготовка проверяет хеши этих входов, лицензии и записи о происхождении кодека.

`base.patch` адаптирует базовые типы, хранение и работу с файлами. `engine-support.patch` содержит поддержку геометрии, ресурсов и состояний устройства. `texture-codec.patch` фиксирует адаптацию BC для совместимости округления с D3DX9.

Для проверки без компилятора Switch запустите `python tools/prepare_matrixlib_core_sources.py --output build/checks/matrixlib-core/prepared-source`. [Сборка](../../docs/BUILDING.md)
