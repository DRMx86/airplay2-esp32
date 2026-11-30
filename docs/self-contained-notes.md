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

### Промени

Само се местят файлове: ядрото се копира в `components/` без промени в кода.

## Открити бъгове (не са поправяни)

(няма засега)
