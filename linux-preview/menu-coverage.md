# Сверка меню с ресурсами Notepad++

Знаменатель: **341 единиц** — строки-команды главного меню ресурса IDR_M30_MENU (menu-data.py читает Notepad_plus.rc), контекстного меню вкладки по умолчанию (NppNotification.cpp) и семейства панелей «Папка как Проект»/«Проект» из menuCmdID.h. Команда, повторённая в нескольких меню, считается один раз. Однотипные семейства сгруппированы: языки IDM_LANG_* (98 строк ресурса) — одна единица, региональные кодировки IDM_FORMAT_* (46 строк) — одна единица; внутри семейства учтён каждый член.

| Статус | Единиц |
| --- | ---: |
| проверено тестом | 182 |
| есть реализация без именующего теста | 60 |
| динамическое семейство | 0 |
| только Win32 | 1 |
| пробел: нет обработчика | 98 |
| **всего** | **341** |

Статусы: **проверено тестом** — id или семейство названо в tests/; **есть реализация без именующего теста** — ссылка в логике порта есть, теста нет; **пробел** — строка генерируется в меню, но ничем не обслуживается и вечно недоступна. Совпадение подписи не считается доказательством: учитываются только ссылки на id команды.

## Семейства

| Семейство | Покрыто | Пробелы внутри | Доказательство |
| --- | --- | --- | --- |
| Языки (IDM_LANG_*) | 94/98 | IDM_LANG_OPENUDLDIR, IDM_LANG_UDLCOLLECTION_PROJECT_SITE, IDM_LANG_USER, IDM_LANG_USER_DLG | languages.h + language-data.py, tests/languages.cpp |
| Региональные кодировки (IDM_FORMAT_*) | 46/46 | — | encodings.h, tests/encodings.cpp |

## Открытые пробелы без обработчика (101 команд, семейства учтены выше)

| Команда | Меню | Строка ресурса | Сочетание по умолчанию |
| --- | --- | --- | --- |
| IDM_ABOUT | &? | About Notepad++ | F1 |
| IDM_CMDLINEARGUMENTS | &? | Command Line Arguments... |  |
| IDM_FORUM | &? | Notepad++ Community (Forum) |  |
| IDM_HOMESWEETHOME | &? | Notepad++ Home |  |
| IDM_ONLINEDOCUMENT | &? | Notepad++ Online User Manual |  |
| IDM_PROJECTPAGE | &? | Notepad++ Project Page |  |
| IDM_CONFUPDATERPROXY | &? | Set Updater Proxy... |  |
| IDM_UPDATE_NPP | &? | Update Notepad++ |  |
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

## Реализовано без именующего теста (60)

| Команда | Меню | Строка ресурса | Связь |
| --- | --- | --- | --- |
| IDM_EDIT_TOGGLESYSTEMREADONLY | &Edit | Read-Only Attribute in Windows | window.cpp |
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

## Только Win32 по согласованию (1)

| Команда | Обоснование |
| --- | --- |
| IDM_DEBUGINFO | reports Win32 module versions and Windows build flags |

## Переводы команд (nativeLang)

| Ресурс | Строк в <Commands> | Команд меню без перевода |
| --- | ---: | --- |
| english.xml | 339 | 20: IDM_VIEW_FOLD_1, IDM_VIEW_FOLD_2, IDM_VIEW_FOLD_3, IDM_VIEW_FOLD_4, IDM_VIEW_FOLD_5, IDM_VIEW_FOLD_6, IDM_VIEW_FOLD_7, IDM_VIEW_FOLD_8… |
| russian.xml | 341 | 20: IDM_VIEW_FOLD_1, IDM_VIEW_FOLD_2, IDM_VIEW_FOLD_3, IDM_VIEW_FOLD_4, IDM_VIEW_FOLD_5, IDM_VIEW_FOLD_6, IDM_VIEW_FOLD_7, IDM_VIEW_FOLD_8… |

Подписи меню подставляются из каталога nativeLang по числовому id с откатом на английский текст ресурса (upstream-menu.h); поведение, зависящее от языка, проверяют tests/ui-language.cpp, tests/preferences-language.cpp и tests/file-language.cpp.
