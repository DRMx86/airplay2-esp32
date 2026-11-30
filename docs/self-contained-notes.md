# Самостоятелен проект: бележки (ROADMAP_SELF_CONTAINED)

Клон `self-contained`. Целта: `git clone` → `idf.py build` без нашите други
хранилища, без patch-ове и без промяна на кода при build.

## Фаза 0: опис (2026-11-30, от `22a306b`)

### Какво се тегли

| Файл | Какво | Версия |
|---|---|---|
| `main/idf_component.yml`, `dependencies.lock` | `ap2_core`, `apple_clock` от `https://github.com/Kristian8606/esp-airplay2-core.git` (`path: components/ap2_core`, `components/apple_clock`) | tag `v1.2.2` = commit `fd6bd0e3a7a1db0fa79ad6db6ccff2346b121bf7` |

Същият commit като в `esp32-airplay2-surround`. Няма `override_path`,
`.gitmodules`, абсолютни пътища, patch-ове, `ExternalProject` или
`FetchContent`. `managed_components/` и `build*` са в `.gitignore` и нищо от
`managed_components/` не е commit-нато.

Собствените зависимости на ядрото (`espressif/libsodium ^1.0.21`,
`espressif/mdns ^1.14.1`) вече са в `main/idf_component.yml`.

### Какво се компилира и ползва

Колонката е AirPlay приемник и ползва цялото ядро:

- HAP pairing;
- plist;
- audio crypto;
- FairPlay;
- RTSP сървъра;
- mDNS обявата;
- `apple_clock`.

## Фаза 4: ядрото в `components/`

- `components/ap2_core` и `components/apple_clock` са `v1.2.2` (`fd6bd0e`),
  взети с `git archive v1.2.2` от esp-airplay2-core. `diff -r` спрямо
  `managed_components/` от последния build преди промяната: еднакви, освен
  `.component_hash` (метаданни на component manager-а) и `.gitattributes` на
  компонента (вече не трябва, `.gitattributes` в корена покрива всичко).
- Запазени: `LICENSE`, `NOTICE`, `PROVENANCE.md`, `README.md` на всеки
  компонент. Лиценз на Remi в ядрото няма: нито в `v1.2.2`, нито в
  историята на компонентите се среща това име. Изключението е FairPlay
  таблицата, описана в `components/ap2_core/NOTICE`.
- **`idf_component.yml` на компонентите остава.** В него са собствените
  зависимости на `ap2_core` (`espressif/libsodium`, `espressif/mdns`).
  Component manager-ът добавя от него `libsodium` към изискванията на
  `ap2_core`, а `CMakeLists.txt` на ядрото не го изброява. Без файла
  build-ът пада с `sodium.h: No such file or directory`, дори когато
  зависимостта е в `main/idf_component.yml`. Във файла има само
  зависимости, без метаданни за registry-то. Затова не е преместен.
- `main/idf_component.yml`: махнати `ap2_core` и `apple_clock`.
- `dependencies.lock`: изтрит и създаден наново от build-а. Спрямо стария
  се различава само по двата махнати компонента и по `manifest_hash`. Всички
  останали версии са същите.
- Без промени по кода. Patch механизъм в това хранилище няма.

### Размер на `.bin` (ESP32-S3, чист build)

| | Преди (`22a306b`) | След |
|---|---|---|
| `airplay-esp32_v4.5.13.bin` | 2 076 720 B | 2 076 720 B (еднакъв) |

## Фаза 6: build тестове (2026-11-30, macOS, ESP-IDF v6.1)

Тестовете са върху чисти clone-ове на клоновете `self-contained` (без
`build/`, `managed_components/` и `sdkconfig`).

| # | Тест | Резултат |
|---|---|---|
| Б1 | Чист clone, после `set-target esp32s3` и `build` за Gateway, колонка и airplay-esp32 | ✓. В логовете няма заявки към наши хранилища. Component manager-ът тегли само от registry-то на Espressif |
| Б2 | Windows 11, `core.autocrlf=true`, без `patch` | чака: няма Windows машина |
| Б3 | Gateway S3, 8 MB и 16 MB (`partitions_16mb.csv`) | ✓ и двете |
| Б4 | Колонка без и с `CONFIG_SPK_AMP_TAS5805M` | ✓ и двете (1 868 224 B и 1 899 136 B) |
| Б5 | Gateway P4 | ✓ |
| Б6 | `grep -rniE "airplay2-core\|\.patch\|ap2_formats.cmake"` без `docs/` | ✓ в нашия код. Остават редове само в копираните файлове на ядрото, които казват откъде идва: `components/ap2_core/NOTICE`, `components/apple_clock/NOTICE`, `components/ap2_core/README.md` и коментар в `components/ap2_core/CMakeLists.txt`. Оставени са нарочно, защото са лиценз и произход. Кристиан решава дали да се пипат |
| Б7 | `managed_components/` и `dependencies.lock*` без `ap2_core` и `apple_clock` | ✓ |
| Б8 | `diff -r` от фази 2–4 | ✓. Разликите са описани по-горе: `#include "sdkconfig.h"`, `#if` за обложките и сигнатурите без `const` |
| Б9 | Размер на `.bin` | ✓, под 1 KB разлика. Таблиците са по-горе |
| Б10 | Втори build без промени | ✓. Пускат се само проверките на размера, нищо не се компилира и не се конфигурира наново |

Хардуер: не е флашвано. Платките на Кристиан са в употреба, затова Ф и К
тестовете остават за него.

## Открити бъгове (не са поправяни)

(няма засега)
