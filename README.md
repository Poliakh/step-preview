<img src="assets/stepthumb-512.png" width="96" align="right" alt="">

# A3D STEP Preview

**Миниатюры и 3D-просмотр файлов STEP и Parasolid X_T прямо в Проводнике Windows.**

Одна программа с одним установщиком для Windows 10/11 x64. Она добавляет к файлам `.step`, `.stp`,
`.x_t` и `.x_b` две вещи:

1. **Миниатюры.** Вместо одинаковых значков Проводник показывает саму деталь в изометрии.
2. **Интерактивный 3D-просмотр в области просмотра** (Alt+P). Модель можно вращать мышью и приближать колесом, не открывая CAD.

| Миниатюры в Проводнике | 3D-просмотр в области просмотра |
| --- | --- |
| ![Миниатюры STEP в Проводнике](docs/preview.png) | ![Вращение модели в области просмотра](docs/preview-3d.png) |

CAD-программа не нужна. STEP читается открытым ядром [Open CASCADE](https://dev.opencascade.org) 7.7.2,
X_T и X_B — собственным модулем по открытому описанию формата (см. ниже). Всё считается на этом
компьютере, файлы никуда не отправляются.

## Установка

1. Скачайте `A3D-STEP-Preview-<версия>-setup.exe` в разделе [**Releases**](../../releases/latest).
2. Запустите его. Нужны права администратора.
3. При желании снимите галочку с ненужной части: «Миниатюры STEP», «3D-просмотр» или
   «Файлы Parasolid X_T / X_B».

> **Windows SmartScreen.** Установщик не подписан, поэтому Windows может показать
> «Система Windows защитила ваш компьютер». Нажмите **Подробнее → Выполнить в любом случае**.

Если на компьютере уже стоят отдельные A3D STEP Thumbnails или экспериментальный
STEP Interactive Preview (`Install.cmd`), установщик сам их уберёт и поставит общую версию.

Тихая установка: `A3D-STEP-Preview-2.3.0-setup.exe /S`.

## Как пользоваться

**Миниатюры:** Проводник → **Вид → Крупные значки** (или «Огромные», «Плитка»).

**3D-просмотр:** Проводник → **Вид → Область просмотра** (Alt+P), выберите файл STEP или X_T.

| Действие | Что делает |
| --- | --- |
| Левая кнопка + перетаскивание | свободное вращение (без ограничения угла); с опцией «вокруг курсора» — вокруг точки детали под курсором |
| Колесо мыши | масштаб (с CAD-навигацией — к точке под курсором) |
| Правая кнопка + перетаскивание | сдвиг модели (только с CAD-навигацией) |
| Двойной щелчок или Home | исходный вид |
| Стрелки (после щелчка в панели) | поворот шагами |
| E (после щелчка в панели) | показать / скрыть рёбра (касательные стыки — штрихпунктиром) |
| N (после щелчка в панели) | включить / выключить CAD-навигацию |
| P (после щелчка в панели) | включить / выключить вращение вокруг точки под курсором |

**CAD-навигация** (по умолчанию выключена): правая кнопка двигает модель, колесо приближает к
точке под курсором. Включается клавишей `N` в области просмотра или компонентом установщика
«Навигация как в CAD». Настройка хранится для каждого пользователя в
`HKCU\Software\AppDataLow\A3D STEP Preview`, значение `CadNavigation` (1 — включена, 0 — выключена).

**Вращение вокруг точки под курсором** (по умолчанию выключено): деталь поворачивается вокруг
точки, на которой нажата левая кнопка (пока тянете, она отмечена оранжевой точкой), а не вокруг
своего центра. Если нажать на пустое место, вращение идёт вокруг центра. Включается клавишей `P`
или компонентом установщика «Вращение вокруг точки под курсором»; значение `OrbitAtCursor` там же.

Без Проводника: перетащите файл STEP или X_T на `preview-test.exe` в папке программы.

### Миниатюры не появились?

Windows может показывать старые значки из кэша:
1. **Очистка диска** → диск C: → отметьте **Эскизы** → ОК.
2. **Диспетчер задач → Проводник → Перезапустить.**

## Удаление

**Параметры → Приложения → Установленные приложения → A3D STEP Preview → Удалить.**
Если до установки у STEP или X_T были другие обработчики (SolidWorks, eDrawings, Fusion), они восстанавливаются.

## Как это устроено

Обе части устроены одинаково. Маленькая DLL, которую загружает Windows, не содержит CAD-кода.
Тяжёлую работу делает отдельный процесс с ограничением по времени. Поэтому большой или битый
файл не может повесить или уронить Проводник.

| Файл | Роль |
| --- | --- |
| `stepthumb.dll` | Обработчик миниатюр (`IThumbnailProvider`). Передаёт файл в `stepthumb-render.exe` по каналу (pipe) и получает обратно картинку. |
| `stepthumb-render.exe` | Читает STEP (Open CASCADE) или X_T / X_B (`src/xt`), строит сетку и рисует программным растеризатором: сглаживание, рёбра, контур. Видеокарта не нужна. Лимит 45 с. |
| `step-preview-2.dll` | Обработчик области просмотра (`IPreviewHandler`), работает в `prevhost.exe`. Создаёт окно в области просмотра и запускает в нём `step-mesh.exe`; сам OpenGL не использует. Если `step-mesh.exe` не смог прочитать файл или упал, запускает его заново (до трёх раз). |
| `step-mesh.exe` | Та же программа, но в режиме `--view <окно>`: читает модель и показывает её через OpenGL в дочернем окне области просмотра, обрабатывает мышь и клавиатуру. Сбой видеодрайвера завершает только этот процесс, Проводник продолжает работать. Режим `--mesh` отдаёт треугольную сетку в stdout. Лимиты: 60 с, 2 ГБ памяти, 128 МБ на файл, до 4 млн треугольников. |
| `preview-test.exe` | Отдельное окно с тем же 3D-компонентом, для проверки и автотеста. |
| `msvcp140*.dll`, `vcruntime140*.dll`, … | Microsoft Visual C++ runtime для обоих EXE. Лежит рядом с ними, отдельно ставить не нужно. |

Регистрация в Windows (всё для всех пользователей, в `HKLM`):

| Обработчик | CLSID | Интерфейс |
| --- | --- | --- |
| Миниатюры | `{AE41D446-CE3B-42C7-9539-7513CF65E803}` | `IThumbnailProvider` `{E357FCCD-…}` |
| 3D-просмотр | `{3B967527-0491-4CED-93A2-E79B3018C612}` | `IPreviewHandler` `{8895B1C6-…}` |

Ограничения 3D-просмотра: модель однотонная, без цветов сборки и CAD-контуров; редактирования нет.

### Файлы Parasolid X_T / X_B

Формат Parasolid открыто описан Siemens в *Parasolid XT Format Reference*. Модуль `src/xt` читает его
сам и не использует ни Parasolid, ни SolidWorks, ни их файлы:

- `xt_reader.cpp` разбирает текстовые (`.x_t`, `.xmt_txt`) и двоичные (`.x_b`, `.xmt_bin`) файлы
  Parasolid 8 и новее. Раскладка полей каждого узла берётся из встроенной таблицы
  `xt_schema_data.inc`: в ней только факты о формате (имена, типы и количество полей для каждой
  версии схемы). Файлы новых версий сами несут свои изменения схемы, они тоже учитываются.
- `xt_build.cpp` переводит геометрию в Open CASCADE: плоскости, цилиндры, конусы, сферы, торы,
  NURBS, поверхности вращения и выдавливания, эквидистанты, скругления (как трубчатые поверхности),
  кривые пересечения и SP-кривые. Топология собирается с общими рёбрами и лечится средствами OCCT.

Результат предназначен для просмотра, а не для моделирования. Не переводятся скругления
переменного радиуса, у которых граница задана на самом скруглении: такая грань может показаться с
небольшой дырой (в проверенных файлах — заметно меньше 1 % граней).

`xt-dump.exe` (не устанавливается) читает X_T / X_B и показывает, что удалось перевести:

```bat
build-msvc\xt-dump.exe деталь.x_t сборка.x_b
build-msvc\xt-dump.exe --seconds 28 большая-сборка.x_t   :: с тем же лимитом времени, что у миниатюр
```

Для разбора трудного файла есть переменные окружения: `XT_DEBUG=1` (ход построения каждой
грани), `XT_TIMING=1` (медленные грани и тела), `XT_MESHDEBUG=1` (время сетки медленных граней), `XT_NOFIX=<номер грани>|*`
(не лечить грань).

**Журнал 3D-просмотра.** Если область просмотра пустая, создайте папку
`%USERPROFILE%\AppData\LocalLow\A3D STEP Preview` (только там `prevhost.exe` может писать) и снова
выберите файл: в `preview.log` появятся вызовы Проводника, запуск `step-mesh.exe` и ошибки.
Удалите папку, и журнал больше не пишется.

**Нагрузочный тест области просмотра.** `preview-stress.exe <список.txt> <журнал> --low --rounds 3 --dwell 0 --paintstorm`
открывает файлы из списка (по одному пути в строке, UTF-8) в настоящем `prevhost.exe` так же, как
Проводник: один объект на все файлы, изменения размера, мышь, клавиши, частая перерисовка. `--low`
запускает его с низким уровнем целостности, как у Проводника. Код выхода — число падений хоста.

Если когда-нибудь понадобится другая схема, папку с файлами схемы Parasolid можно указать в
переменной `XT_SCHEMA_DIR`: они заменят встроенную таблицу. Таблицу заново делает
`python tools/gen_xt_schema.py <папка схем> > src/xt/xt_schema_data.inc`.

## Структура репозитория

```
src/handler/        stepthumb.dll        — обработчик миниатюр
src/renderer/       stepthumb-render.exe — рендер миниатюр; он же step-mesh.exe (режимы --view и --mesh;
                    3D-окно — mesh_view.cpp)
src/xt/             чтение Parasolid X_T / X_B (xt_reader) и перевод в Open CASCADE (xt_build)
src/preview/        step-preview-2.dll   — обработчик области просмотра (3D)
tools/              preview_test.cpp (тестовое окно), preview_stress.cpp (нагрузочный тест), xt_dump.cpp, gen_xt_schema.py,
                    test_handler.cpp, make_sample.cpp, make_icon.py
tests/              тестовые STEP-файлы
installer/          installer.nsi (NSIS), build.cmd, collect-payload.ps1, ПРОЧИТАЙ.txt
scripts/windows/    сборка всего на Windows (MSVC)
build.sh            сборка миниатюр на Linux (MinGW-w64), по желанию
CMakeLists.txt      MSVC-сборка: оба обработчика, оба EXE, preview-test.exe, xt-dump.exe
licenses/           LGPL 2.1 и исключение Open CASCADE
```

## Сборка из исходников

Сборка состоит из двух шагов. Первый запуск собирает минимальный статический Open CASCADE (это долго), дальше он используется повторно.

**1. Программы** (`stepthumb.dll`, `stepthumb-render.exe`, `step-preview-2.dll`, `step-mesh.exe`, `preview-test.exe`): Windows, Visual Studio 2022+ или Build Tools с компонентом «Разработка классических приложений на C++»:

```bat
scripts\windows\build-all.cmd     :: -> build-msvc\
```

Миниатюры можно по-прежнему собрать и на Linux / WSL через MinGW-w64: `bash build.sh` (-> `build-win/`),
тогда установщику нужно указать `-ThumbDir build-win`.

Держите репозиторий в коротком пути (например, `C:\src\step-preview`). При слишком длинном пути MSVC и CMake упираются в лимит Windows в 260 символов.

**2. Установщик:** нужен [NSIS 3](https://nsis.sourceforge.io) (`makensis` в PATH или переменная `MAKENSIS`):

```bat
installer\build.cmd               :: -> installer\A3D-STEP-Preview-<версия>-setup.exe
```

`build.cmd` вызывает `collect-payload.ps1`. Тот собирает в `installer\payload\` готовые файлы из
`build-msvc\`, Visual C++ runtime из Visual Studio, лицензии и `ПРОЧИТАЙ.txt`.
Другие папки с файлами можно указать так: `installer\build.cmd -ThumbDir <папка> -PreviewDir <папка>`.

Автотест 3D-просмотра (проверяет загрузку, вращение, масштаб, сброс, полный оборот, сдвиг правой
кнопкой и вращение вокруг курсора; кадры берутся из самого просмотра, а не с экрана, поэтому тест
проходит, даже если окно закрыто другим):

```bat
preview-test.exe tests\sample-bracket.step --selftest <папка для кадров>
preview-test.exe tests\sample-bracket.step --selftest <папка> --registered   :: через установленную регистрацию, как в Проводнике
```

## Происхождение и лицензии

- Миниатюры: [A3D STEP Thumbnails](https://github.com/AlexPrint3D/step-thumbnails) от A3D (AlexPrint3D), лицензия MIT.
  Это **неофициальная сборка**. Автор A3D её не выпускал.
- 3D-просмотр (`src/preview`, режимы `--view` и `--mesh` в рендере, `src/renderer/mesh_view.cpp`, `tools/preview_test.cpp`), чтение X_T / X_B (`src/xt`) и общий установщик добавлены в этом репозитории. Лицензия та же, MIT ([LICENSE](LICENSE)).
- `stepthumb-render.exe` и `step-mesh.exe` статически собраны с [Open CASCADE Technology](https://dev.opencascade.org) 7.7.2
  (LGPL 2.1 с исключением Open CASCADE, см. [licenses/](licenses)). Исходники и скрипты для пересборки с любой совместимой версией OCCT лежат здесь же.

---

## English summary

**A3D STEP Preview** is one installer for Windows 10/11 x64. It adds two things to `.step` / `.stp` and Parasolid
`.x_t` / `.x_b` files in Explorer:
isometric **thumbnails** (based on [A3D STEP Thumbnails](https://github.com/AlexPrint3D/step-thumbnails), MIT)
and an **interactive 3D preview pane** (Alt+P: drag to rotate, wheel to zoom, double-click to reset, E to show or hide edges;
optional CAD navigation, N: right-drag moves, the wheel zooms toward the cursor;
optional rotation about the point under the cursor, P).
STEP is read by Open CASCADE 7.7.2; X_T / X_B by an own reader written from the public Parasolid XT Format
Reference (no Parasolid or SolidWorks needed). Both run in a separate, time-limited process, so Explorer never hangs.
Download the setup from [Releases](../../releases/latest). The build steps are described above:
`scripts\windows\build-all.cmd` (MSVC, everything), `installer\build.cmd` (NSIS); `build.sh` (MinGW) is optional.
This is an unofficial build, not released by A3D.
