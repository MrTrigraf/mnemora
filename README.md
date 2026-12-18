<p align="left">
  <a href="README.en.md"><kbd>English</kbd></a>
  <kbd><b>Русский</b></kbd>
</p>

# Mnemora

[![Тесты](https://github.com/MrTrigraf/mnemora/actions/workflows/test.yml/badge.svg)](https://github.com/MrTrigraf/mnemora/actions/workflows/test.yml)
![Версия](https://img.shields.io/badge/version-1.1.1-FFD60A?style=flat-square)
![Qt](https://img.shields.io/badge/Qt-6-41CD52?style=flat-square&logo=qt&logoColor=white)
![Wayland](https://img.shields.io/badge/Linux-Wayland-1793D1?style=flat-square&logo=linux&logoColor=white)
![Лицензия](https://img.shields.io/badge/license-MIT-blue?style=flat-square)

Локальный редактор Markdown-заметок, кода и конфигов. Обычные файлы на диске, без облака, аккаунтов и плагинов. Интерфейс в духе Plain: Qt 6 Quick/QML, один активный файл и минимум настроек.

## Содержание

- [Возможности](#возможности)
- [Скриншоты](#скриншоты)
- [Производительность и сравнение с Obsidian](#производительность-и-сравнение-с-obsidian)
- [Установка](#установка)
- [Запуск](#запуск)
- [Горячие клавиши](#горячие-клавиши)
- [Настройки и темы](#настройки-и-темы)
- [Разработка](#разработка)
- [Лицензия](#лицензия)

## Возможности

- **Markdown Live Preview.** Таблицы GFM, callout-блоки, frontmatter, чекбоксы, блоки кода с подсветкой, wikilinks, embeds, теги, обратные ссылки и перенос строк. Активный блок редактируется как исходник.
- **Хранилище — любая папка.** Ленивое дерево, быстрый переход `Ctrl+O`, полнотекстовый поиск, шаблоны, иконки, файловые операции и корзина.
- **Редактор кода и конфигов.** 37 языков, распространённые кодировки, сохранение BOM и переводов строк, атомарная запись, контроль внешних изменений, undo/redo, IME и масштаб.
- **Git.** Diff, stage/unstage, commit, pull, push, разрешение конфликтов и askpass в отдельном окне.
- **Большие файлы.** Отрисовка только видимой области; после 10 MiB подсветка и Live Preview отключаются, подсветку можно включить вручную.
- **Настройка.** Внешняя тема `theme.json` с горячей перезагрузкой, масштаб интерфейса, номера строк и выбор режима Markdown по умолчанию.

## Скриншоты

![Mnemora — Markdown Live Preview](docs/screenshots/live-preview.png)

| Главное меню | Быстрый переход |
| :---: | :---: |
| ![Главное меню Mnemora](docs/screenshots/main-menu.png) | ![Быстрый переход по файлам](docs/screenshots/quick-open.png) |

## Производительность и сравнение с Obsidian

Замеры 2026-12-18: Mnemora 1.0.0 и Obsidian 1.15.1 на реальном vault (155 МБ,
498 файлов, 209 Markdown-заметок, 5 community-плагинов; крупнейшая заметка
188 250 Б). Профили конфигурации и кэша изолированы, медиана двух запусков,
память — сумма PSS/RSS по дереву процессов, page cache ОС не сбрасывался.

| Метрика | Mnemora, заметка | Mnemora, vault | Obsidian, vault + заметка |
|---|---:|---:|---:|
| Холодный старт | 660 мс | 338 мс | 866 мс; окно через 519 мс |
| Тёплый старт | 563 мс | 267 мс | 884 мс; окно через 493 мс |
| Peak PSS, холодный / тёплый | 97 / 94 MiB | 96 / 93 MiB | 434 / 419 MiB |
| Peak RSS, холодный / тёплый | 175 / 171 MiB | 174 / 170 MiB | 797 / 776 MiB |
| CPU за 8 с | 0.93 / 0.86 с | 0.46 / 0.37 с | 3.82 / 3.05 с |
| Процессов | 1 | 1 | 6 |

| | Mnemora | Obsidian |
|---|---:|---:|
| Установленный размер приложения | 1.86 MiB | 23.81 MiB + Electron 337.98 MiB = 361.79 MiB |
| Сжатые пакеты | 0.92 MiB | 6.26 + 95.98 = 102.24 MiB |
| Пользовательские данные | config 0.4 KiB, cache 0.90 MiB, метаданных vault нет | `~/.config/obsidian` 42.7 MiB; `.obsidian` vault 9.7 MiB, из них Excalidraw около 8 MiB |
| Прямые зависимости | 4 (+ 2 опциональных) | 5, включая `electron43` |
| Полное дерево зависимостей Arch | 144 пакета / 832.50 MiB; вместе с приложением 834.36 MiB | 189 пакетов / 1136.66 MiB; вместе с приложением 1160.47 MiB |
| Реально установлено в транзакции на этой системе | 1 пакет, зависимости уже были | 2 пакета: `obsidian` и `electron43` |

Примечание: Obsidian в тесте загружал 5 плагинов; Mnemora плагинов не имеет.
Полное дерево зависимостей включает уже установленные базовые библиотеки Arch.

## Установка

### Arch Linux

Скачайте `mnemora-x86_64.pkg.tar.zst` и `SHA256SUMS` из [GitHub Releases](https://github.com/MrTrigraf/mnemora/releases/latest), затем проверьте и установите пакет:

```sh
sha256sum -c SHA256SUMS
sudo pacman -U mnemora-x86_64.pkg.tar.zst
```

### Клонирование

```sh
git clone https://github.com/MrTrigraf/mnemora.git
# или по SSH
git clone git@github.com:MrTrigraf/mnemora.git
```

### Сборка пакета

```sh
cd mnemora/packaging
makepkg -si
```

### Из исходников

```sh
cd mnemora
./bin/build
sudo make -C build install
```

Для сборки нужны `qmake6`, `g++`, `make` и модули Qt 6 Core, Gui, Qml, Quick, QuickControls2, Network и Test. Установка кладёт приложение, desktop-файл, иконку, README и лицензии в `/usr`.

## Запуск

```sh
mnemora            # главное меню
mnemora ~/Notes    # открыть папку как хранилище
mnemora file.md    # открыть отдельный файл
mnemora --help
```

Файл открывается в одиночном редакторе, папка — как хранилище. Без аргументов показывается главное меню с последними папками.

## Горячие клавиши

| Клавиши | Действие |
| --- | --- |
| `Ctrl+O` | Быстрый переход по файлам хранилища или открыть файл |
| `Ctrl+Shift+F` | Полнотекстовый поиск по хранилищу |
| `Ctrl+F` / `Ctrl+H` | Поиск / поиск с заменой |
| `Ctrl+E` | Live Preview / исходник Markdown |
| `Ctrl+S` | Сохранить файл |
| `Ctrl+B` | Показать или скрыть сайдбар |
| `Ctrl+N` / `Ctrl+Shift+N` | Новый файл / новая папка |
| `Ctrl+,` | Настройки |
| `F1` | Все горячие клавиши |

## Настройки и темы

Конфигурация хранится в `~/.config/mnemora/`; путь можно переопределить переменной `MNEMORA_CONFIG_DIR`.

- `settings.json` — последние папки, геометрия окна, ширина сайдбара, масштаб, номера строк и Live Preview по умолчанию.
- `theme.json` — необязательная тема, в том числе через симлинк. Поддерживается схема версии 1, неполная палитра дополняется автоматически, изменения применяются без перезапуска.

## Разработка

```sh
./bin/build   # сборка
./bin/test    # 60 Qt-тестов и smoke-проверки
./bin/bench   # бенчмарк 1, 10, 50 и 100 MiB
```

Стек: C++17, Qt 6 Quick/QML, qmake6 и make; CMake не используется. Пакет и релиз собираются в GitHub Actions.

## Лицензия

Проект распространяется по лицензии [MIT](LICENSE). Сторонние компоненты и их лицензии перечислены в [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
