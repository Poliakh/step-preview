<img src="assets/stepthumb-512.png" width="96" align="right" alt="">

# A3D STEP Preview

**Миниатюры и 3D-просмотр STEP-файлов прямо в Проводнике Windows.**

Одна программа с одним установщиком для Windows 10/11 x64. Она добавляет к файлам `.step` и `.stp` две вещи:

1. **Миниатюры.** Вместо одинаковых значков Проводник показывает саму деталь в изометрии.
2. **Интерактивный 3D-просмотр в области просмотра** (Alt+P). Модель можно вращать мышью и приближать колесом, не открывая CAD.

| Миниатюры в Проводнике | 3D-просмотр в области просмотра |
| --- | --- |
| ![Миниатюры STEP в Проводнике](docs/preview.png) | ![Вращение модели в области просмотра](docs/preview-3d.png) |

CAD-программа не нужна. STEP читается открытым ядром [Open CASCADE](https://dev.opencascade.org) 7.7.2. Всё считается на этом компьютере, файлы никуда не отправляются.

## Установка

1. Скачайте `A3D-STEP-Preview-<версия>-setup.exe` в разделе [**Releases**](../../releases/latest).
2. Запустите его. Нужны права администратора.
3. При желании снимите галочку с ненужной части: «Миниатюры STEP» или «3D-просмотр».

> **Windows SmartScreen.** Установщик не подписан, поэтому Windows может показать
> «Система Windows защитила ваш компьютер». Нажмите **Подробнее → Выполнить в любом случае**.

Если на компьютере уже стоят отдельные A3D STEP Thumbnails или экспериментальный
STEP Interactive Preview (`Install.cmd`), установщик сам их уберёт и поставит общую версию.

Тихая установка: `A3D-STEP-Preview-2.0.0-setup.exe /S`.

## Как пользоваться

**Миниатюры:** Проводник → **Вид → Крупные значки** (или «Огромные», «Плитка»).

**3D-просмотр:** Проводник → **Вид → Область просмотра** (Alt+P), выберите файл STEP.

| Действие | Что делает |
| --- | --- |
| Левая кнопка + перетаскивание | свободное вращение (без ограничения угла) |
| Колесо мыши | масштаб |
| Двойной щелчок или Home | исходный вид |
| Стрелки (после щелчка в панели) | поворот шагами |

Без Проводника: перетащите STEP-файл на `preview-test.exe` в папке программы.

### Миниатюры не появились?

Windows может показывать старые значки из кэша:
1. **Очистка диска** → диск C: → отметьте **Эскизы** → ОК.
2. **Диспетчер задач → Проводник → Перезапустить.**

## Удаление

**Параметры → Приложения → Установленные приложения → A3D STEP Preview → Удалить.**
Если до установки у STEP были другие обработчики (SolidWorks, eDrawings, Fusion), они восстанавливаются.

## Как это устроено

Обе части устроены одинаково. Маленькая DLL, которую загружает Windows, не содержит CAD-кода.
Тяжёлую работу делает отдельный процесс с ограничением по времени. Поэтому большой или битый
файл не может повесить или уронить Проводник.

| Файл | Роль |
| --- | --- |
| `stepthumb.dll` | Обработчик миниатюр (`IThumbnailProvider`). Передаёт STEP в `stepthumb-render.exe` по каналу (pipe) и получает обратно картинку. |
| `stepthumb-render.exe` | Читает STEP (Open CASCADE), строит сетку и рисует программным растеризатором: сглаживание, рёбра, контур. Видеокарта не нужна. Лимит 45 с. |
| `step-preview-2.dll` | Обработчик области просмотра (`IPreviewHandler`), работает в `prevhost.exe`. Показывает модель через OpenGL и обрабатывает мышь и клавиатуру. |
| `step-mesh.exe` | Тот же код чтения STEP, но в режиме `--mesh`: отдаёт в DLL треугольную сетку. Лимиты: 60 с, 2 ГБ памяти, 128 МБ на файл, до 4 млн треугольников. |
| `preview-test.exe` | Отдельное окно с тем же 3D-компонентом, для проверки и автотеста. |
| `msvcp140*.dll`, `vcruntime140*.dll`, … | Microsoft Visual C++ runtime для `step-mesh.exe`. Лежит рядом с ним, отдельно ставить не нужно. |

Регистрация в Windows (всё для всех пользователей, в `HKLM`):

| Обработчик | CLSID | Интерфейс |
| --- | --- | --- |
| Миниатюры | `{AE41D446-CE3B-42C7-9539-7513CF65E803}` | `IThumbnailProvider` `{E357FCCD-…}` |
| 3D-просмотр | `{3B967527-0491-4CED-93A2-E79B3018C612}` | `IPreviewHandler` `{8895B1C6-…}` |

Ограничения 3D-просмотра: модель однотонная, без цветов сборки и CAD-контуров; редактирования нет.

## Структура репозитория

```
src/handler/        stepthumb.dll        — обработчик миниатюр
src/renderer/       stepthumb-render.exe — рендер миниатюр; он же step-mesh.exe (режим --mesh)
src/preview/        step-preview-2.dll   — обработчик области просмотра (3D)
tools/              preview_test.cpp (тестовое окно), test_handler.cpp, make_sample.cpp, make_icon.py
tests/              тестовые STEP-файлы
installer/          installer.nsi (NSIS), build.cmd, collect-payload.ps1, ПРОЧИТАЙ.txt
scripts/windows/    сборка 3D-просмотра на Windows (MSVC)
build.sh            сборка миниатюр на Linux (MinGW-w64)
CMakeLists.txt      MSVC-сборка: step-preview-2.dll, step-mesh.exe, preview-test.exe
licenses/           LGPL 2.1 и исключение Open CASCADE
```

## Сборка из исходников

Сборка состоит из трёх шагов. Первый запуск собирает минимальный статический Open CASCADE (это долго), дальше он используется повторно.

**1. Миниатюры** (`stepthumb.dll`, `stepthumb-render.exe`): Linux / WSL, Ubuntu 24.04:

```bash
sudo apt install mingw-w64 cmake ninja-build git
bash build.sh            # -> build-win/
```

**2. 3D-просмотр** (`step-preview-2.dll`, `step-mesh.exe`, `preview-test.exe`): Windows, Visual Studio 2022+ или Build Tools с компонентом «Разработка классических приложений на C++»:

```bat
scripts\windows\build-all.cmd     :: -> build-msvc\
```

Держите репозиторий в коротком пути (например, `C:\src\step-preview`). При слишком длинном пути MSVC и CMake упираются в лимит Windows в 260 символов.

**3. Установщик:** нужен [NSIS 3](https://nsis.sourceforge.io) (`makensis` в PATH или переменная `MAKENSIS`):

```bat
installer\build.cmd               :: -> installer\A3D-STEP-Preview-<версия>-setup.exe
```

`build.cmd` вызывает `collect-payload.ps1`. Тот собирает в `installer\payload\` готовые файлы из
`build-win\` и `build-msvc\`, Visual C++ runtime из Visual Studio, лицензии и `ПРОЧИТАЙ.txt`.
Другие папки с файлами можно указать так: `installer\build.cmd -ThumbDir <папка> -PreviewDir <папка>`.

Автотест 3D-просмотра (проверяет загрузку, вращение, масштаб, сброс и полный оборот):

```bat
preview-test.exe tests\sample-bracket.step --selftest <папка для кадров>
preview-test.exe tests\sample-bracket.step --selftest <папка> --registered   :: через установленную регистрацию, как в Проводнике
```

## Происхождение и лицензии

- Миниатюры: [A3D STEP Thumbnails](https://github.com/AlexPrint3D/step-thumbnails) от A3D (AlexPrint3D), лицензия MIT.
  Это **неофициальная сборка**. Автор A3D её не выпускал.
- 3D-просмотр (`src/preview`, режим `--mesh` в рендере, `tools/preview_test.cpp`) и общий установщик добавлены в этом репозитории. Лицензия та же, MIT ([LICENSE](LICENSE)).
- `stepthumb-render.exe` и `step-mesh.exe` статически собраны с [Open CASCADE Technology](https://dev.opencascade.org) 7.7.2
  (LGPL 2.1 с исключением Open CASCADE, см. [licenses/](licenses)). Исходники и скрипты для пересборки с любой совместимой версией OCCT лежат здесь же.

---

## English summary

**A3D STEP Preview** is one installer for Windows 10/11 x64. It adds two things to `.step` / `.stp` files in Explorer:
isometric **thumbnails** (based on [A3D STEP Thumbnails](https://github.com/AlexPrint3D/step-thumbnails), MIT)
and an **interactive 3D preview pane** (Alt+P: drag to rotate, wheel to zoom, double-click to reset).
STEP is read by Open CASCADE 7.7.2 in a separate, time-limited process, so Explorer never hangs.
Download the setup from [Releases](../../releases/latest). The build steps are described above:
`build.sh` (MinGW, thumbnails), `scripts\windows\build-all.cmd` (MSVC, preview), `installer\build.cmd` (NSIS).
This is an unofficial build, not released by A3D.
