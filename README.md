# Sonic Heroes — Free Flight Mod

A mod for the PC version of **Sonic Heroes** (`Tsonic_win.exe`) that adds a first-person free flight mode controlled with mouse and keyboard. It works as an ASI plugin: it is loaded by the game at startup and does not modify the game's own files.

---

## Features

- **Free flight** of the team leader in any level: movement in any direction relative to the camera view, flying through walls and outside the level.
- **First-person view**: the camera is placed at the character's position and rotated with the mouse (yaw/pitch look), the mouse cursor is hidden while flying.
- **Smooth acceleration/braking** — speed changes are not instant.
- **Flight speed adjustment** with keys `1`–`9` and `0` (from 1x to 60x; `0` = 3x the `9` speed).
- **Character invisibility**: while free flight is active in a stage, the character models, their shadows and the shimmering aura/sphere effect around them are not drawn.
- **Immunity to deadly surfaces below the level**: while flight is enabled, the character does not die from death collisions (`xx.cl`) below the level. At the same time **the Goal Ring keeps working** — the level can be completed as usual. When flight is turned off or you leave the level, normal death from falling returns.
- The mode state is not saved: after restarting the game, flight is disabled again.

---

## Bindings

### Enabling / disabling the mode

On the **File Select** screen, enter the following sequence; repeat the same sequence to disable it:

| # | Button (gamepad) | Default key (PC) |
|---|---|---|
| 1 | Up | ↑ |
| 2 | Up | ↑ |
| 3 | Down | ↓ |
| 4 | Down | ↓ |
| 5 | Left | ← |
| 6 | Right | → |
| 7 | Left | ← |
| 8 | Right | → |
| 9 | Confirm (Jump / Action / Start) | Space / Enter |
| 10 | Cancel (Action) | X |

There are no notifications after entering the code. To check whether the mod works, simply enter any level with any team.
If the camera becomes first-person, the mod is working correctly.

After entering, the log (`SonicHeroes.FreeFlight.log`) records `free flight ENABLED` / `free flight DISABLED`.

### Controls in flight (in a level)

| Action | Keys / buttons |
|---|---|
| Look (yaw / pitch) | **Mouse** (movement) |
| Look without a mouse | **Page Up** — up, **Page Down** — down |
| Turn left / right | Camera turn keys (Camera L / Camera R; default `Shift` / `Ctrl`) |
| Forward / backward along the view | **↑** / **↓** (or gamepad stick / d-pad) |
| Strafe left / right | **←** / **→** |
| Ascend | **Space** (Jump) or **LMB** |
| Descend | **X** (Action) or **RMB** |
| Flight speed | **1** — 1.0x, **2** — 1.25x, **3** — 1.5x, **4** — 1.75x, **5** — 2.0x, **6** — 2.5x, **7** — 3.0x, **8** — 10x, **9** — 20x, **0** — 60x (top-row digits or NumPad) |
| Exit the mode | The same sequence on the File Select screen |

Base flight parameters: horizontal speed 42 units/s, vertical (Space/X, LMB/RMB) 30 units/s, mouse sensitivity 0.0022 rad/pixel. The speed multiplier `1`–`9`, `0` applies to all speed components.

> Mouse: LMB = ascend, RMB = descend work only when flight mode is active in a level and only inside the game window.

---

## Installation

Requires the PC version of Sonic Heroes with a working ASI loader (the game folder next to `Tsonic_win.exe` must contain `dinput8.dll` — as in the original `SONICHEROES` build this mod was made for; Ultimate ASI Loader / Reloaded will also work).

### Installing via install.bat

1. Close the game.
2. Open a terminal in the mod folder.
3. Enter the file name install.bat and the path to the game in quotes.

```
install.bat "D:\Games\SONICHEROES"
```

Without an argument, the script will try to use the `..\SONICHEROES` folder next to the mod folder.

The script copies:
- `SonicHeroes.FreeFlight.asi` and `SonicHeroes.FreeFlightMouse.asi` → `<game>\scripts\`
- the same two files → `<game>\dvdroot\scripts\`
- `SonicHeroes.FreeFlight.asi` → `<game>\dvdroot\`

(Duplication into `dvdroot` is needed because different game launchers use different working directories.)

### Manual installation

1. Copy the files from the `asi` folder into the `scripts` folder inside the game folder.

### Uninstallation

Delete `SonicHeroes.FreeFlight.asi` and `SonicHeroes.FreeFlightMouse.asi` from `scripts\`, `dvdroot\scripts\` and `dvdroot\` (and, if desired, the logs `SonicHeroes.FreeFlight.log`, `SonicHeroes.FreeFlightMouse.log` from `scripts\`). The game will return to normal behavior.

---

## How it works (briefly)

The mod hooks functions of `Tsonic_win.exe` in process memory (the EXE file on disk is not modified):

| Game function | Address (RVA from 0x400000) | Purpose |
|---|---|---|
| `ADV_FILESELECT::tick` | `0x44CFC0` | entering the sequence on the File Select screen |
| `TObjOldPlayer::UpdateFrame` | `0x580E20` | overriding the leader's position/velocity, rotating the model |
| `TObjCamera::updateCameraParameter` | `0x6207A0` | first-person camera |
| `RpClumpRender` | `0x66B4F0` | attempt to hide character models (does not work in the current version) |
| `ACTION::Exec` (in `FreeFlightMouse.asi`) | `0x402CA0` | reading LMB/RMB and passing them to the main mod |

- Death protection: while flying, the flag `ModeSwitch.NoDeathFromFall` is set (`[ModeSwitch + 0x23] = 1`), which the game checks before testing deadly collisions. The original value is restored when flight is disabled, the level is exited, or the mod is unloaded. The Goal Ring logic is not affected.
- `SonicHeroes.FreeFlightMouse.asi` finds the main ASI via `GetModuleHandleA("SonicHeroes.FreeFlight.asi")` and calls its exported functions `FreeFlight_IsActive` / `FreeFlight_SetMouseButtons`. Therefore the main ASI must be named exactly `SonicHeroes.FreeFlight.asi`.
- While running, the ASIs write logs next to themselves: `scripts\SonicHeroes.FreeFlight.log` and `scripts\SonicHeroes.FreeFlightMouse.log`.

---

## Building from source

Requires 32-bit MinGW-w64 (`build.bat` has the path `C:\MinGW\bin\g++.exe` hardcoded; if it is located elsewhere, adjust the `CXX` variable in both `build.bat` files).

```bat
cd source\SonicHeroes.FreeFlight
build.bat
cd ..\SonicHeroes.FreeFlightMouse
build.bat
```

The output is `SonicHeroes.FreeFlight.asi` and `SonicHeroes.FreeFlightMouse.asi` (next to the sources). Flags: `-m32 -shared -O2 -fno-exceptions -fno-rtti -mno-sse -mno-mmx -static-libgcc -static-libstdc++`.

---

## Known limitations

- The mod is tied to a specific version of `Tsonic_win.exe` (addresses and byte signatures are checked at load time; on mismatch the hooks are not installed and the log will contain `init: failed to install one or more hooks`). A different EXE version will require recalculating the addresses.
- Character invisibility only applies in a stage while free flight is active; in menus and on the team selection screen the character models are still shown.
- The mode is not saved between game launches.
- The mod has not been tested in network/multiplayer modes or on other versions of the game.

---
---

# Sonic Heroes — Free Flight Mod (RU)

Мод для PC-версии **Sonic Heroes** (`Tsonic_win.exe`), добавляющий режим свободного полёта от первого лица с управлением мышью и клавиатурой. Работает как ASI-плагин: подгружается игрой при старте, файлы самой игры не изменяет.

---

## Что умеет

- **Свободный полёт** лидера команды в любом уровне: движение в любом направлении по взгляду камеры, полёт сквозь стены и за пределы уровня.
- **Вид от первого лица**: камера ставится на место персонажа и вращается мышью (обзор по yaw/pitch), курсор мыши на время полёта скрывается.
- **Плавное ускорение/торможение** — скорость меняется не рывком.
- **Регулировка скорости полёта** клавишами `1`–`9` и `0` (от 1x до 60x; `0` = в 3 раза быстрее `9`).
- **Невидимость персонажей**: пока полёт активен в уровне, модели персонажей, их тени и переливающийся эффект-сфера вокруг них не отрисовываются.
- **Иммунитет к смертельным поверхностям под уровнем**: пока полёт включён, персонаж не умирает от death-коллизий (`xx.cl`) под уровнем. При этом **конечное кольцо (Goal Ring) продолжает работать** — уровень можно завершить как обычно. При выключении полёта/выходе из уровня обычная смерть от падения возвращается.
- Состояние режима не сохраняется: после перезапуска игры полёт снова выключен.

---

## Бинды

### Включение / выключение режима

На экране **выбора файла сохранения** (`File Select`) набери последовательность, затем то же самое повтори для выключения:

| # | Кнопка (геймпад) | Клавиша по умолчанию (PC) |
|---|---|---|
| 1 | Вверх | ↑ |
| 2 | Вверх | ↑ |
| 3 | Вниз | ↓ |
| 4 | Вниз | ↓ |
| 5 | Влево | ← |
| 6 | Вправо | → |
| 7 | Влево | ← |
| 8 | Вправо | → |
| 9 | Подтверждение (Jump / Action / Start) | Пробел / Enter |
| 10 | Отмена (Action) | X |

Никаких уведомлений после ввода кода не будет, а чтобы проверить работает ли мод, просто зайдите в любой уровень за любую команду.
Если вид камеры становится от первого лица - то мод успешно работает.

После ввода в лог (`SonicHeroes.FreeFlight.log`) пишется `free flight ENABLED` / `free flight DISABLED`.

### Управление в полёте (в уровне)

| Действие | Клавиши / кнопки |
|---|---|
| Обзор (yaw / pitch) | **Мышь** (движение) |
| Обзор без мыши | **Page Up** — вверх, **Page Down** — вниз |
| Поворот влево / вправо | Клавиши поворота камеры (Camera L / Camera R; по умолчанию `Shift` / `Ctrl`) |
| Вперёд / назад по взгляду | **↑** / **↓** (или стик/крестовина геймпада) |
| Стрейф влево / вправо | **←** / **→** |
| Подъём | **Пробел** (Jump) или **ЛКМ** |
| Спуск | **X** (Action) или **ПКМ** |
| Скорость полёта | **1** — 1.0x, **2** — 1.25x, **3** — 1.5x, **4** — 1.75x, **5** — 2.0x, **6** — 2.5x, **7** — 3.0x, **8** — 10x, **9** — 20x, **0** — 60x (основные цифры или NumPad) |
| Выход из режима | Та же последовательность на экране выбора файла сохранения |

Базовые параметры полёта: горизонтальная скорость 42 ед./с, вертикальная (Пробел/X, ЛКМ/ПКМ) 30 ед./с, чувствительность мыши 0.0022 рад/пиксель. Множитель скорости `1`–`9`, `0` применяется ко всем составляющим скорости.

> Мышь: ЛКМ = подъём, ПКМ = спуск работают только когда режим полёта активен в уровне и только в окне игры.

---

## Установка

Нужна PC-версия Sonic Heroes с уже работающим ASI-загрузчиком (в папке игры рядом с `Tsonic_win.exe` должен быть `dinput8.dll` — как в оригинальной сборке `SONICHEROES`, для которой делался мод; подойдёт и Ultimate ASI Loader / Reloaded).

### Установка через install.bat

1. Закрой игру.
2. Откройте терминал в папке с модом
3. Введите имя файла install.bat и в кавычках путь до игры

```
install.bat "D:\Games\SONICHEROES"
```

Без аргумента скрипт попробует взять папку `..\SONICHEROES` рядом с папкой мода.

Скрипт копирует:
- `SonicHeroes.FreeFlight.asi` и `SonicHeroes.FreeFlightMouse.asi` → `<игра>\scripts\`
- те же два файла → `<игра>\dvdroot\scripts\`
- `SonicHeroes.FreeFlight.asi` → `<игра>\dvdroot\`

(Дублирование в `dvdroot` нужно, потому что разные запускалки игры используют разные рабочие каталоги.)

### Установка в ручную

1. Скопируйте файлы из папки asi в папку scripts внутри папки игры

### Удаление

Удали `SonicHeroes.FreeFlight.asi` и `SonicHeroes.FreeFlightMouse.asi` из `scripts\`, `dvdroot\scripts\` и `dvdroot\` (и при желании логи `SonicHeroes.FreeFlight.log`, `SonicHeroes.FreeFlightMouse.log` из `scripts\`). Игра вернётся к обычному поведению.

---

## Как это устроено (кратко)

Мод ставит хуки на функции `Tsonic_win.exe` в памяти процесса (файл EXE на диске не изменяется):

| Функция игры | Адрес (RVA от 0x400000) | Назначение |
|---|---|---|
| `ADV_FILESELECT::tick` | `0x44CFC0` | ввод последовательности на экране выбора сохранения |
| `TObjOldPlayer::UpdateFrame` | `0x580E20` | подмена позиции/скорости лидера, поворот модели |
| `TObjCamera::updateCameraParameter` | `0x6207A0` | камера от первого лица |
| `RpClumpRender` | `0x66B4F0` | попытка скрыть модели персонажей (в текущей версии не срабатывает) |
| `ACTION::Exec` (в `FreeFlightMouse.asi`) | `0x402CA0` | чтение ЛКМ/ПКМ и передача в основной мод |

- Защита от смерти: на время полёта выставляется флаг `ModeSwitch.NoDeathFromFall` (`[ModeSwitch + 0x23] = 1`), который игра проверяет перед тестом смертельных коллизий. Исходное значение восстанавливается при отключении полёта, выходе из уровня или выгрузке мода. Логика Goal Ring не затрагивается.
- `SonicHeroes.FreeFlightMouse.asi` находит основной ASI через `GetModuleHandleA("SonicHeroes.FreeFlight.asi")` и вызывает его экспортные функции `FreeFlight_IsActive` / `FreeFlight_SetMouseButtons`. Поэтому основной ASI должен называться именно `SonicHeroes.FreeFlight.asi`.
- При работе рядом с ASI пишутся логи: `scripts\SonicHeroes.FreeFlight.log` и `scripts\SonicHeroes.FreeFlightMouse.log`.

---

## Сборка из исходников

Нужен 32-битный MinGW-w64 (в `build.bat` прописан путь `C:\MinGW\bin\g++.exe`; при другом расположении поправь переменную `CXX` в обоих `build.bat`).

```bat
cd source\SonicHeroes.FreeFlight
build.bat
cd ..\SonicHeroes.FreeFlightMouse
build.bat
```

На выходе получаются `SonicHeroes.FreeFlight.asi` и `SonicHeroes.FreeFlightMouse.asi` (рядом с исходниками). Флаги: `-m32 -shared -O2 -fno-exceptions -fno-rtti -mno-sse -mno-mmx -static-libgcc -static-libstdc++`.

---

## Известные ограничения

- Мод привязан к конкретной версии `Tsonic_win.exe` (адреса и байтовые сигнатуры проверяются при загрузке; при несовпадении хуки не ставятся, в логе будет `init: failed to install one or more hooks`). Для другой версии EXE потребуется пересчёт адресов.
- Невидимость персонажей действует только в уровне при активном полёте; в меню и на экране выбора команды модели персонажей по-прежнему видны.
- Режим не сохраняется между запусками игры.
- В сетевых/мультиплеерных режимах и на других версиях игры мод не проверялся.
