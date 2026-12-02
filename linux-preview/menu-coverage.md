# Сверка меню с ресурсами Notepad++

Знаменатель: **369 единиц** — строки-команды главного меню ресурса IDR_M30_MENU (menu-data.py читает Notepad_plus.rc), контекстного меню вкладки по умолчанию (NppNotification.cpp) и наборы команд панелей из fileBrowser_rc.h/ProjectPanel_rc.h (28 определений; определение не означает показанный пункт). Команда, повторённая в нескольких меню, считается один раз. Однотипные семейства сгруппированы: языки IDM_LANG_* (98 строк ресурса) — одна единица, региональные кодировки IDM_FORMAT_* (46 строк) — одна единица; внутри семейства учтён каждый член.

| Счётчик | Единиц |
| --- | ---: |
| есть ссылка в тесте (не доказательство поведения) | 183 |
| ссылка в логике порта, тест не именует | 86 |
| динамическое семейство | 0 |
| согласованное отложенное поведение первого выпуска | 2 |
| пробел: нет обработчика | 98 |
| **всего** | **369** |

«Есть ссылка в тесте» — текстовое совпадение id в сценарном тесте: связь, а не доказательство поведения. Структурные проверки присутствия/порядка (toolbar.cpp) и сама эта сверка из доказательств исключены. Настоящие пользовательские проверки по группам — в разделе «Поведенческие доказательства по группам» ниже.

## Семейства

| Семейство | Покрыто регистрацией | Не покрыто внутри |
| --- | --- | --- |
| Языки (IDM_LANG_*) | 94/98 | IDM_LANG_OPENUDLDIR, IDM_LANG_UDLCOLLECTION_PROJECT_SITE, IDM_LANG_USER, IDM_LANG_USER_DLG |
| Региональные кодировки (IDM_FORMAT_*) | 46/46 | — |

## Контекстное меню редактора

Образец оригинала — CONTEXTMENU_XML_CONTENT (NppConstants.h): команды Edit по именам (Cut, Copy, Paste, Delete, Select all, Begin/End Select, Begin/End Select in Column Mode, UPPERCASE, lowercase, Open File, Search on Internet, Toggle Single Line Comment, Block Comment, Block Uncomment, Hide lines) и числовые id семейства стилей токенов Mark: IDM_SEARCH_CLEARALLMARKS, IDM_SEARCH_MARKALLEXT1, IDM_SEARCH_MARKALLEXT2, IDM_SEARCH_MARKALLEXT3, IDM_SEARCH_MARKALLEXT4, IDM_SEARCH_MARKALLEXT5, IDM_SEARCH_MARKONEEXT1, IDM_SEARCH_MARKONEEXT2, IDM_SEARCH_MARKONEEXT3, IDM_SEARCH_MARKONEEXT4, IDM_SEARCH_MARKONEEXT5, IDM_SEARCH_UNMARKALLEXT1, IDM_SEARCH_UNMARKALLEXT2, IDM_SEARCH_UNMARKALLEXT3, IDM_SEARCH_UNMARKALLEXT4, IDM_SEARCH_UNMARKALLEXT5. Порт создаёт editorContextMenu (window.cpp) из 7 команд: IDM_EDIT_UNDO, IDM_EDIT_REDO, IDM_EDIT_CUT, IDM_EDIT_COPY, IDM_EDIT_PASTE, IDM_EDIT_DELETE, IDM_EDIT_SELECTALL. Существенные пробелы против образца: Begin/End Select обычный и колоночный, UPPERCASE/lowercase, Open File, Search on Internet; пункты стилей токенов не вынесены (семейство Mark доступно из главного меню и проверено mark-dialog.cpp/mark-styles.cpp). Undo/Redo в образце отсутствуют — расширение порта.

## Согласованное отложенное поведение первого выпуска (2)

Не пробелы и не реализация: решение пользователя — обновление установкой нового пакета в тот же префикс, встроенная проверка обновлений не переносится в первом выпуске.

| Команда | Меню | Строка ресурса | Основание |
| --- | --- | --- | --- |
| IDM_CONFUPDATERPROXY | &? | Set Updater Proxy... | настройка proxy встроенного обновлятора — отложена вместе с WinGUp |
| IDM_UPDATE_NPP | &? | Update Notepad++ | встроенная проверка обновлений WinGUp отложена решением пользователя; согласованный путь — установка нового пакета в тот же префикс (tests/upgrade.py) |

## Открытые пробелы без обработчика (101 команд, семейства учтены выше)

| Команда | Меню | Строка ресурса | Сочетание по умолчанию |
| --- | --- | --- | --- |
| IDM_ABOUT | &? | About Notepad++ | F1 |
| IDM_CMDLINEARGUMENTS | &? | Command Line Arguments... |  |
| IDM_DEBUGINFO | &? | Debug Info... |  |
| IDM_FORUM | &? | Notepad++ Community (Forum) |  |
| IDM_HOMESWEETHOME | &? | Notepad++ Home |  |
| IDM_ONLINEDOCUMENT | &? | Notepad++ Online User Manual |  |
| IDM_PROJECTPAGE | &? | Notepad++ Project Page |  |
| IDM_EDIT_MULTISELECTSSKIP | &Edit | Skip Current && Go to Next Multi-select |  |
| IDM_EDIT_MULTISELECTUNDO | &Edit | Undo the Latest Added Multi-Select |  |
| IDM_EDIT_AUTOCOMPLETE | &Edit › &Auto-Completion | Function Completion | Ctrl+Spacebar |
| IDM_EDIT_FUNCCALLTIP | &Edit › &Auto-Completion | Function Parameters Hint | Ctrl+Shift+Spacebar |
| IDM_EDIT_FUNCCALLTIP_NEXT | &Edit › &Auto-Completion | Function Parameters Next Hint | Alt+Down |
| IDM_EDIT_FUNCCALLTIP_PREVIOUS | &Edit › &Auto-Completion | Function Parameters Previous Hint | Alt+Up |
| IDM_EDIT_AUTOCOMPLETE_PATH | &Edit › &Auto-Completion | Path Completion | Ctrl+Alt+Spacebar |
| IDM_EDIT_AUTOCOMPLETE_CURRENTFILE | &Edit › &Auto-Completion | Word Completion | Ctrl+Enter |
| IDM_EDIT_EOL2WS | &Edit › &Blank Operations | EOL to Space |  |
| IDM_EDIT_SW2TAB_ALL | &Edit › &Blank Operations | Space to TAB (All) |  |
| IDM_EDIT_SW2TAB_LEADING | &Edit › &Blank Operations | Space to TAB (Leading) |  |
| IDM_EDIT_TAB2SW | &Edit › &Blank Operations | TAB to Space |  |
| IDM_EDIT_TRIMLINEHEAD | &Edit › &Blank Operations | Trim Leading Space |  |
| IDM_EDIT_TRIM_BOTH | &Edit › &Blank Operations | Trim Leading and Trailing Space |  |
| IDM_EDIT_TRIMTRAILING | &Edit › &Blank Operations | Trim Trailing Space |  |
| IDM_EDIT_TRIMALL | &Edit › &Blank Operations | Trim both and EOL to Space |  |
| IDM_EDIT_REDACT_SELECTION | &Edit › &On Selection | &Redact Selection █ (Shift: ●) |  |
| IDM_EDIT_CHANGESEARCHENGINE | &Edit › &On Selection | Change Search Engine... |  |
| IDM_EDIT_OPENSELECTEDFILEFOLDERINEXPLORER | &Edit › &On Selection | Open Containing Folder in Explorer |  |
| IDM_EDIT_OPENSELECTEDFILETOEDIT | &Edit › &On Selection | Open File |  |
| IDM_EDIT_SEARCHONINTERNET | &Edit › &On Selection | Search on Internet |  |
| IDM_EDIT_COPY_BINARY | &Edit › &Paste Special | Copy Binary Content |  |
| IDM_EDIT_CUT_BINARY | &Edit › &Paste Special | Cut Binary Content |  |
| IDM_EDIT_PASTE_BINARY | &Edit › &Paste Special | Paste Binary Content |  |
| IDM_EDIT_PASTE_AS_HTML | &Edit › &Paste Special | Paste HTML Content |  |
| IDM_EDIT_PASTE_AS_RTF | &Edit › &Paste Special | Paste RTF Content |  |
| IDM_EDIT_STREAM_COMMENT | &Edit › Co&mment/Uncomment | Block Comment | Ctrl+Shift+Q |
| IDM_EDIT_STREAM_UNCOMMENT | &Edit › Co&mment/Uncomment | Block Uncomment |  |
| IDM_EDIT_BLOCK_COMMENT_SET | &Edit › Co&mment/Uncomment | Single Line Comment | Ctrl+K |
| IDM_EDIT_BLOCK_UNCOMMENT | &Edit › Co&mment/Uncomment | Single Line Uncomment | Ctrl+Shift+K |
| IDM_EDIT_BLOCK_COMMENT | &Edit › Co&mment/Uncomment | Toggle Single Line Comment | Ctrl+Q |
| IDM_EDIT_COPY_ALL_PATHS | &Edit › Cop&y to Clipboard | Copy All File Paths |  |
| IDM_EDIT_COPY_ALL_NAMES | &Edit › Cop&y to Clipboard | Copy All Filenames |  |
| IDM_EDIT_INSERT_DATETIME_CUSTOMIZED | &Edit › Insert | Date Time (customized) |  |
| IDM_EDIT_INSERT_DATETIME_LONG | &Edit › Insert | Date Time (long) |  |
| IDM_EDIT_INSERT_DATETIME_SHORT | &Edit › Insert | Date Time (short) |  |
| IDM_EDIT_MULTISELECTALL | &Edit › Multi-select All | Ignore Case && Whole Word |  |
| IDM_EDIT_MULTISELECTALLMATCHCASEWHOLEWORD | &Edit › Multi-select All | Match Case && Whole Word |  |
| IDM_EDIT_MULTISELECTALLMATCHCASE | &Edit › Multi-select All | Match Case Only |  |
| IDM_EDIT_MULTISELECTALLWHOLEWORD | &Edit › Multi-select All | Match Whole Word Only |  |
| IDM_EDIT_MULTISELECTNEXT | &Edit › Multi-select Next | Ignore Case && Whole Word |  |
| IDM_EDIT_MULTISELECTNEXTMATCHCASEWHOLEWORD | &Edit › Multi-select Next | Match Case && Whole Word |  |
| IDM_EDIT_MULTISELECTNEXTMATCHCASE | &Edit › Multi-select Next | Match Case Only |  |
| IDM_EDIT_MULTISELECTNEXTWHOLEWORD | &Edit › Multi-select Next | Match Whole Word Only |  |
| IDM_FILE_PRINT | &File | &Print... | Ctrl+P |
| IDM_FILE_PRINTNOW | &File | Print No&w |  |
| IDM_LANG_USER_DLG | &Language › User Defined Language | Define your language... |  |
| IDM_LANG_UDLCOLLECTION_PROJECT_SITE | &Language › User Defined Language | Notepad++ User Defined Languages Collection |  |
| IDM_LANG_OPENUDLDIR | &Language › User Defined Language | Open User Defined Language folder... |  |
| IDM_MACRO_PLAYBACKRECORDEDMACRO | &Macro | &Playback | Ctrl+Shift+P |
| IDM_MACRO_RUNMULTIMACRODLG | &Macro | &Run a Macro Multiple Times... |  |
| IDM_MACRO_SAVECURRENTMACRO | &Macro | &Save Current Recorded Macro... |  |
| IDM_MACRO_STOPRECORDINGMACRO | &Macro | S&top Recording |  |
| IDM_MACRO_STARTRECORDINGMACRO | &Macro | Start Re&cording |  |
| IDM_SETTING_OPENPLUGINSDIR | &Plugins | Open Plugins Folder... |  |
| IDM_EXECUTE | &Run | &Run... | F5 |
| IDM_EXECUTE_VALIDATE_SHORTCUTSXML | &Run | Validate shortcuts.xml |  |
| IDM_SEARCH_FINDINCREMENT | &Search | &Incremental Search | Ctrl+Alt+I |
| IDM_SEARCH_FINDCHARINRANGE | &Search | Find characters in rang&e... |  |
| IDM_SEARCH_CLEAR_CHANGE_HISTORY | &Search › Change History | Clear Change History |  |
| IDM_SEARCH_CHANGED_NEXT | &Search › Change History | Go to Next Change |  |
| IDM_SEARCH_CHANGED_PREV | &Search › Change History | Go to Previous Change |  |
| IDM_VIEW_DOC_MAP | &View | &Document Map |  |
| IDM_VIEW_HIDELINES | &View | &Hide Lines | Alt+H |
| IDM_VIEW_POSTIT | &View | &Post-It | F12 |
| IDM_VIEW_ALWAYSONTOP | &View | Always on &Top |  |
| IDM_VIEW_DISTRACTIONFREE | &View | D&istraction Free Mode |  |
| IDM_VIEW_FUNC_LIST | &View | Function &List |  |
| IDM_EDIT_RTL | &View | T&ext Direction RTL | Ctrl+Alt+R |
| IDM_EDIT_LTR | &View | Te&xt Direction LTR | Ctrl+Alt+L |
| IDM_VIEW_FULLSCREENTOGGLE | &View | To&ggle Full Screen Mode | F11 |
| IDM_VIEW_LOAD_IN_NEW_INSTANCE | &View › &Move/Clone Current Document | &Open in New Instance |  |
| IDM_VIEW_GOTO_NEW_INSTANCE | &View › &Move/Clone Current Document | Mo&ve to New Instance |  |
| IDM_VIEW_IN_CHROME | &View › &View Current File in | &Chrome |  |
| IDM_VIEW_IN_EDGE | &View › &View Current File in | &Edge |  |
| IDM_VIEW_IN_FIREFOX | &View › &View Current File in | &Firefox |  |
| IDM_VIEW_IN_IE | &View › &View Current File in | &IE |  |
| IDM_SETTING_EDITCONTEXTMENU | Se&ttings | Edit Popup ContextMenu |  |
| IDM_SETTING_SHORTCUT_MAPPER | Se&ttings | Shortcut Mapper... |  |
| IDM_LANGSTYLE_CONFIG_DLG | Se&ttings | Style Configurator... |  |
| IDM_SETTING_IMPORTPLUGIN | Se&ttings › Import | Import plugin(s)... |  |
| IDM_SETTING_IMPORTSTYLETHEMES | Se&ttings › Import | Import style theme(s)... |  |
| IDM_TOOL_MD5_GENERATEFROMFILE | T&ools › MD5 | Generate from files... |  |
| IDM_TOOL_MD5_GENERATEINTOCLIPBOARD | T&ools › MD5 | Generate from selection into clipboard |  |
| IDM_TOOL_MD5_GENERATE | T&ools › MD5 | Generate... |  |
| IDM_TOOL_SHA1_GENERATEFROMFILE | T&ools › SHA-1 | Generate from files... |  |
| IDM_TOOL_SHA1_GENERATEINTOCLIPBOARD | T&ools › SHA-1 | Generate from selection into clipboard |  |
| IDM_TOOL_SHA1_GENERATE | T&ools › SHA-1 | Generate... |  |
| IDM_TOOL_SHA256_GENERATEFROMFILE | T&ools › SHA-256 | Generate from files... |  |
| IDM_TOOL_SHA256_GENERATEINTOCLIPBOARD | T&ools › SHA-256 | Generate from selection into clipboard |  |
| IDM_TOOL_SHA256_GENERATE | T&ools › SHA-256 | Generate... |  |
| IDM_TOOL_SHA512_GENERATEFROMFILE | T&ools › SHA-512 | Generate from files... |  |
| IDM_TOOL_SHA512_GENERATEINTOCLIPBOARD | T&ools › SHA-512 | Generate from selection into clipboard |  |
| IDM_TOOL_SHA512_GENERATE | T&ools › SHA-512 | Generate... |  |

## Ссылка в логике без именующего теста (85)

| Команда | Меню | Строка ресурса | Связь |
| --- | --- | --- | --- |
| IDM_EDIT_TOGGLESYSTEMREADONLY | &Edit | Read-Only Attribute in Windows | window.cpp |
| IDM_FORMAT_TOMAC | &Edit › &EOL Conversion | Macintosh (CR) | window.cpp |
| IDM_FORMAT_TODOS | &Edit › &EOL Conversion | Windows (CR LF) | window.cpp |
| IDM_EDIT_SPLIT_LINES | &Edit › &Line Operations | Split Lines | edit-commands.h |
| IDM_EDIT_CURRENTDIRTOCLIP | &Edit › Cop&y to Clipboard | Copy Current Dir. Path | window.cpp |
| IDM_EDIT_FILENAMETOCLIP | &Edit › Cop&y to Clipboard | Copy Current Filename | window.cpp |
| IDM_EDIT_FULLPATHTOCLIP | &Edit › Cop&y to Clipboard | Copy Current Full File path | window.cpp |
| IDM_EDIT_SETREADONLYFORALLDOCS | &Edit › Read-&Only in Notepad++ | Read-Only for All Documents | window.cpp |
| IDM_FILE_CLOSEALL_UNCHANGED | &File › Close &Multiple Documents | Close All Unchanged | window.cpp |
| IDM_FILE_CLOSEALL_TORIGHT | &File › Close &Multiple Documents | Close All to the Right | window.cpp |
| IDM_SEARCH_GOTOLINE | &Search | &Go to... | navigation.h, window.cpp |
| IDM_SEARCH_GOTOPREVFOUND | &Search | Previous Search Resul&t | window.cpp |
| IDM_FOCUS_ON_FOUND_RESULTS | &Search | Search Results &Window | window.cpp |
| IDM_SEARCH_NEXT_BOOKMARK | &Search › &Bookmark | Next Bookmark | bookmarks.h |
| IDM_SEARCH_PREV_BOOKMARK | &Search › &Bookmark | Previous Bookmark | bookmarks.h |
| IDM_VIEW_FOLD_CURRENT | &View | Fold Current Level | folding.h |
| IDM_VIEW_SYNSCROLLV | &View | Sy&nchronize Vertical Scrolling | window.cpp |
| IDM_VIEW_SYNSCROLLH | &View | Syn&chronize Horizontal Scrolling | window.cpp |
| IDM_VIEW_UNFOLDALL | &View | Unfold All | folding.h |
| IDM_VIEW_UNFOLD_CURRENT | &View | Unfold Current Level | folding.h |
| IDM_VIEW_ZOOMOUT | &View › &Zoom | Zoom &Out (Ctrl+Mouse Wheel Down) | window.cpp |
| IDM_VIEW_FOLD_1 | &View › Fold Level | 1 | folding.h |
| IDM_VIEW_FOLD_2 | &View › Fold Level | 2 | folding.h |
| IDM_VIEW_FOLD_3 | &View › Fold Level | 3 | folding.h |
| IDM_VIEW_FOLD_4 | &View › Fold Level | 4 | folding.h |
| IDM_VIEW_FOLD_5 | &View › Fold Level | 5 | folding.h |
| IDM_VIEW_FOLD_6 | &View › Fold Level | 6 | folding.h |
| IDM_VIEW_FOLD_7 | &View › Fold Level | 7 | folding.h |
| IDM_VIEW_FOLD_8 | &View › Fold Level | 8 | folding.h |
| IDM_VIEW_TAB2 | &View › Ta&b | 2nd Tab | арифметический цикл по диапазону id |
| IDM_VIEW_TAB3 | &View › Ta&b | 3rd Tab | арифметический цикл по диапазону id |
| IDM_VIEW_TAB4 | &View › Ta&b | 4th Tab | арифметический цикл по диапазону id |
| IDM_VIEW_TAB5 | &View › Ta&b | 5th Tab | арифметический цикл по диапазону id |
| IDM_VIEW_TAB6 | &View › Ta&b | 6th Tab | арифметический цикл по диапазону id |
| IDM_VIEW_TAB7 | &View › Ta&b | 7th Tab | арифметический цикл по диапазону id |
| IDM_VIEW_TAB8 | &View › Ta&b | 8th Tab | арифметический цикл по диапазону id |
| IDM_VIEW_TAB9 | &View › Ta&b | 9th Tab | арифметический цикл по диапазону id |
| IDM_VIEW_TAB_COLOUR_1 | &View › Ta&b | Apply Color 1 | tab-colours.h, window.cpp |
| IDM_VIEW_TAB_COLOUR_2 | &View › Ta&b | Apply Color 2 | арифметический цикл по диапазону id |
| IDM_VIEW_TAB_COLOUR_4 | &View › Ta&b | Apply Color 4 | арифметический цикл по диапазону id |
| IDM_VIEW_TAB_COLOUR_5 | &View › Ta&b | Apply Color 5 | window.cpp |
| IDM_VIEW_TAB_START | &View › Ta&b | First Tab | window.cpp |
| IDM_VIEW_TAB_END | &View › Ta&b | Last Tab | window.cpp |
| IDM_VIEW_TAB_MOVEBACKWARD | &View › Ta&b | Move Tab Backward | window.cpp |
| IDM_VIEW_TAB_MOVEFORWARD | &View › Ta&b | Move Tab Forward | window.cpp |
| IDM_VIEW_GOTO_END | &View › Ta&b | Move to End | window.cpp |
| IDM_VIEW_UNFOLD_1 | &View › Unfold Level | 1 | folding.h |
| IDM_VIEW_UNFOLD_2 | &View › Unfold Level | 2 | folding.h |
| IDM_VIEW_UNFOLD_3 | &View › Unfold Level | 3 | folding.h |
| IDM_VIEW_UNFOLD_4 | &View › Unfold Level | 4 | folding.h |
| IDM_VIEW_UNFOLD_5 | &View › Unfold Level | 5 | folding.h |
| IDM_VIEW_UNFOLD_6 | &View › Unfold Level | 6 | folding.h |
| IDM_VIEW_UNFOLD_7 | &View › Unfold Level | 7 | folding.h |
| IDM_VIEW_UNFOLD_8 | &View › Unfold Level | 8 | folding.h |
| IDM_WINDOW_SORT_FS_ASC | &Window › Sort By | Content Length Ascending | арифметический цикл по диапазону id |
| IDM_WINDOW_SORT_FS_DSC | &Window › Sort By | Content Length Descending | арифметический цикл по диапазону id |
| IDM_WINDOW_SORT_FD_ASC | &Window › Sort By | Modified Time Ascending | арифметический цикл по диапазону id |
| IDM_WINDOW_SORT_FN_DSC | &Window › Sort By | Name Z to A | арифметический цикл по диапазону id |
| IDM_WINDOW_SORT_FP_ASC | &Window › Sort By | Path A to Z | арифметический цикл по диапазону id |
| IDM_WINDOW_SORT_FP_DSC | &Window › Sort By | Path Z to A | арифметический цикл по диапазону id |
| IDM_WINDOW_SORT_FT_ASC | &Window › Sort By | Type A to Z | арифметический цикл по диапазону id |
| IDM_WINDOW_SORT_FT_DSC | &Window › Sort By | Type Z to A | арифметический цикл по диапазону id |
| IDM_FORMAT_CONV2_UTF_16LE | E&ncoding | Convert to UTF-16 LE BOM | window.cpp |
| IDM_FORMAT_UTF_16BE | E&ncoding | UTF-16 BE BOM | window.cpp |
| IDM_FILEBROWSER_ADDROOT | Папка как Проект | IDM_FILEBROWSER_ADDROOT | workspace-panel.h |
| IDM_FILEBROWSER_CMDHERE | Папка как Проект | IDM_FILEBROWSER_CMDHERE | workspace-panel.h |
| IDM_FILEBROWSER_COPYFILENAME | Папка как Проект | IDM_FILEBROWSER_COPYFILENAME | workspace-panel.h |
| IDM_FILEBROWSER_COPYPATH | Папка как Проект | IDM_FILEBROWSER_COPYPATH | workspace-panel.h |
| IDM_FILEBROWSER_EXPLORERHERE | Папка как Проект | IDM_FILEBROWSER_EXPLORERHERE | workspace-panel.h |
| IDM_FILEBROWSER_OPENINNPP | Папка как Проект | IDM_FILEBROWSER_OPENINNPP | workspace-panel.h |
| IDM_FILEBROWSER_REMOVEALLROOTS | Папка как Проект | IDM_FILEBROWSER_REMOVEALLROOTS | workspace-panel.h |
| IDM_FILEBROWSER_REMOVEROOTFOLDER | Папка как Проект | IDM_FILEBROWSER_REMOVEROOTFOLDER | workspace-panel.h |
| IDM_PROJECT_ADDFILES | Проект | IDM_PROJECT_ADDFILES | project-panel.h |
| IDM_PROJECT_ADDFILESRECUSIVELY | Проект | IDM_PROJECT_ADDFILESRECUSIVELY | project-panel.h |
| IDM_PROJECT_DELETEFILE | Проект | IDM_PROJECT_DELETEFILE | project-panel.h |
| IDM_PROJECT_DELETEFOLDER | Проект | IDM_PROJECT_DELETEFOLDER | project-panel.h |
| IDM_PROJECT_MODIFYFILEPATH | Проект | IDM_PROJECT_MODIFYFILEPATH | project-panel.h |
| IDM_PROJECT_NEWFOLDER | Проект | IDM_PROJECT_NEWFOLDER | project-panel.h |
| IDM_PROJECT_NEWPROJECT | Проект | IDM_PROJECT_NEWPROJECT | project-panel.h |
| IDM_PROJECT_NEWWS | Проект | IDM_PROJECT_NEWWS | project-panel.h |
| IDM_PROJECT_OPENWS | Проект | IDM_PROJECT_OPENWS | project-panel.h |
| IDM_PROJECT_RELOADWS | Проект | IDM_PROJECT_RELOADWS | project-panel.h |
| IDM_PROJECT_RENAME | Проект | IDM_PROJECT_RENAME | project-panel.h |
| IDM_PROJECT_SAVEACOPYASWS | Проект | IDM_PROJECT_SAVEACOPYASWS | project-panel.h |
| IDM_PROJECT_SAVEASWS | Проект | IDM_PROJECT_SAVEASWS | project-panel.h |

## Переводы команд (nativeLang)

Выборка: команды главного меню с числовым id (без панелей и вкладки — они в других разделах XML, без сгруппированных семейств и динамики). Для строки, которой нет в <Commands> самого оригинала, действует исходный fallback — английский текст ресурса меню; это НЕ недостающий перевод, а устройство оригинала.

| Ресурс | Строк в <Commands> | Из выборки имеют запись | Без записи в оригинале (fallback) |
| --- | ---: | ---: | --- |
| english.xml | 339 | 318/338 | 20: IDM_VIEW_FOLD_1, IDM_VIEW_FOLD_2, IDM_VIEW_FOLD_3, IDM_VIEW_FOLD_4, IDM_VIEW_FOLD_5, IDM_VIEW_FOLD_6… |
| russian.xml | 341 | 318/338 | 20: IDM_VIEW_FOLD_1, IDM_VIEW_FOLD_2, IDM_VIEW_FOLD_3, IDM_VIEW_FOLD_4, IDM_VIEW_FOLD_5, IDM_VIEW_FOLD_6… |

Выборки EN и RU по наличию записи совпадают полностью — языкового расхождения нет. Совпадение самих подписей проверяется живой сверкой tests/menu-parity.

## Поведенческие доказательства по группам

| Группа | Сценарии |
| --- | --- |
| Файл: открытие/сохранение/сессии | documents.cpp, sessions.py, absent-files.py — открытие, правка, сохранение по байтам, авария и восстановление черновиков |
| Правка строк/сортировка | line-sort.cpp (16 команд на эталонах), column-editor.cpp, edit-commands.cpp |
| Буфер обмена | clipboard-history.cpp — история и вставка из панели |
| Поиск и замена | find-in-files.py, replace-in-files.py, mark-dialog.cpp, mark-styles.cpp — включая пакетную замену с отменой |
| Кодировки и концы строк | encodings.cpp, file-language.cpp, sessions.py (CP932/CP950 по байтам), documents.cpp (EOL) |
| Языки Lexilla | languages.cpp — выбор языка меняет подсветку и сохраняется |
| Вкладки и две области | tab-context.cpp, split-views.py, pinned-tabs.cpp, windows-dialog.cpp |
| Панель «Папка как Проект» | workspace.py — корни, контекстные команды, терминал/PowerShell |
| Проект-панели | project-panel.py — XML-области, команды редактирования, сохранение копии |
| Внешние программы | desktop-folders.py — терминал/PowerShell/стандартное приложение через реальные запуски-рекордеры |
| Переводы интерфейса | ui-language.cpp, preferences-language.cpp, file-language.cpp — подписи против nativeLang |
| Плагин XML Tools | xmltools.py + приёмка packaging.py — Pretty print по эталону QuickXml |
| Группы пробелов из раздела выше | доказательств нет — команды не обслуживаются |

## Воспроизводимая сверка живого меню

tests/menu-parity.cpp (зонд LD_PRELOAD) выводит реальное установленное меню построчно (id, глубина, путь, подпись с легендой, ВСЕ сочетания QAction, enabled/visible) в EN и RU; tests/menu-parity.py сравнивает с ресурсами: точная упорядоченная числовая последовательность с кратностью (не distinct и не подпоследовательность), подписи байт-в-байт с мнемониками & против nativeLang Commands/Item либо исходного fallback, заголовки попапов против Entries/SubEntries nativeLang, полные наборы привязок включая альтернативные (реализованная команда резервирует все клавиши ресурса независимо от временного enabled; нереализованная не резервирует клавиши, но показывает легенду — критерий различения Ctrl+P против Ctrl+S). Динамические строки плагинов отделены явным семейством, сканируемым из регистрации самого плагина. Отрицательные контроли компаратора на копии выгрузки: неверная клавиша, лишний/пропущенный/переставленный id, потеря альтернативной клавиши и мнемоники — все обнаруживаются.
