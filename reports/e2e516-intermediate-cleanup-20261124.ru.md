# Удаление промежуточных NRO

Удаляются только перечисленные NRO из dist; ELF, manifest, README, журналы, отчёты и проверенные/текущие сборки сохраняются.

| Версия | SHA-256 | Байты | Статус |
| --- | --- | ---: | --- |
| v8 | `d7eb7e5fb1429d5b76e5160454cd5a06a3a8a662fd76ce2c0892f29722f9a2cf` | 21092549 | удалён |
| v9 | `ab88514cf5407799dabb083ef54f06fd9119440d29d29992c410114c396d44dc` | 21092549 | удалён |
| v10 | `52c4feb1095974d63dd5aa8ecc1237e95bea93c3e2dd5d7bcdad426ce95887ad` | 21096645 | удалён |
| v11 | `182b4d603041251e7678f5067d0b16bb90339f048c74fc9666df4a26875dff38` | 21096645 | удалён |
| v12 | `752abb6b2d46f96e7a88aaaa246b6a7dfd78fa14aea252d5813c693b1e06245a` | 21096645 | удалён |
| v15 | `3094655502d3d2bc790152c0df2e4c35ec0d233df0edb7b375f4d95794c6498f` | 21096645 | удалён |
| v16 | `e134848f18947884180dc9922987b273a9eabb40dc4b7c5844ca938f0a6f6d96` | 21096645 | удалён |
| v17 | `c7e1c50abe3df3d56bc79623e38200263a38410962b69d3dcf9a7d1ada6c817e` | 21096645 | удалён |
| v18 | `75231cf37cb70c27410978ff30386fe37988a8ad781caa83121ee256893f52cb` | 21096645 | удалён |
| v19 | `5952b0831a9a877ca57dd75396c815eb2b69ec0fd32bb3ce4b7f412475cfef50` | 21100741 | удалён |
| v20 | `78a6c20dc9fda798a97f177d5e299d4d829c729c315c9b51b5bfd2c6acd4b29c` | 21100741 | удалён |
| v21 | `c5451f14587f1a6b042a9bb093d17254eaec7f516533755364525c08f48f28ed` | 21100741 | удалён |
| v22 | `1d2af9358fd9358de6ed6f3fc2f8c56396664eff3c7c871f7e2381707be777e0` | 21100741 | удалён |

## Инвентарь v30

Скрипты сборки v25/v26 используют сохранённые manifest, README и matching ELF. У старых executable host/ARM64 нет потребителей в тестовых скриптах. Контрольные NRO v23/v24/v28 сверены по SHA-256.

| Файл | Байты | SHA-256 | Назначение и зависимости |
|---|---:|---|---|
| `dist/integrated-e2e516-test-20261124-25/srhd-integrated-test.nro` | 21104837 | `26639b52a803b492f5a134c776ba1355a8d0f32ea8c7aebc58d474ed7e1c0d68` | SDK, аппаратная проверка не проводилась. Сохранены ELF, manifest и README. |
| `dist/integrated-e2e516-test-20261124-26/srhd-integrated-test.nro` | 21104837 | `c176e5eac27de344c9ffd40dea427d1f40b11e60fa1ca7a8acd40fd9c8acb8e0` | SDK, аппаратная проверка не проводилась. Сохранены ELF, manifest и README. |
| `build/matrixgame/e2e516-decode-v29-checks-1/host` | 2341160 | `c24e63abc917a6eadaa59d3a46fb923ec7e6c1682cc904e99305abbe5bb5ea91` | Воспроизводимый тестовый executable, заменён свежей проверкой. Исходные fixtures сохранены. |
| `build/matrixgame/e2e516-decode-v29-checks-1/arm64` | 886176 | `36f692bc1171f1e86fc69210763f761c90acd54cf45779c4a936e4e8fd6fb324` | Воспроизводимый тестовый executable, заменён свежей проверкой. Исходные fixtures сохранены. |
| `build/matrixgame/e2e516-decode-v29-checks-2/host` | 2442584 | `da508f7bab8e84b48e4f4030371b6a0f905dfa6c181cbfc9e13c23a894a9f753` | Воспроизводимый тестовый executable, заменён свежей проверкой. Исходные fixtures сохранены. |
| `build/matrixgame/e2e516-decode-v29-checks-2/arm64` | 892512 | `1a2cf2c6805a978d70ab0cb0322394d1290c33d9e15c45b932fda9aec0d50220` | Воспроизводимый тестовый executable, заменён свежей проверкой. Исходные fixtures сохранены. |

Удалён `dist/integrated-e2e516-test-20261124-25/srhd-integrated-test.nro`.

Удалён `dist/integrated-e2e516-test-20261124-26/srhd-integrated-test.nro`.

Удалён `build/matrixgame/e2e516-decode-v29-checks-1/host`.

Удалён `build/matrixgame/e2e516-decode-v29-checks-1/arm64`.

Удалён `build/matrixgame/e2e516-decode-v29-checks-2/host`.

Удалён `build/matrixgame/e2e516-decode-v29-checks-2/arm64`.

Освобождено 48772106 байт.
