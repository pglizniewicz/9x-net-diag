/*
 * Resource identifiers. Shared by the .rc file and the C sources.
 */
#ifndef RESOURCE_H
#define RESOURCE_H

#define IDI_APP             1
#define IDB_STATUS          2       /* status icons, CheckState order */

#define IDD_DIAG            100
#define IDD_KVPAGE          101
#define IDD_ADAPTERS        102
#define IDD_CHECKPAGE       103
#define IDD_COMPUTERS       104
#define IDD_ASKSHARES       105
#define IDD_ABOUT           106

#define IDC_TREE            1001
#define IDC_LIST            1002
#define IDC_PROPERTIES      1003
#define IDC_REFRESH         1004
#define IDC_REPORT          1005
#define IDC_STATUS          1006
#define IDC_CHECKS          1007
#define IDC_LABEL           1008
#define IDC_HINT            1009
#define IDC_HINTGROUP       1010
#define IDC_OPEN            1011
#define IDC_ASK_TEXT        1012
#define IDC_ASK_ALWAYS      1013
#define IDC_ABOUT_NAME      1014
#define IDC_ABOUT_VERSION   1015
#define IDC_ABOUT_LABEL     1016
#define IDC_ABOUT_URL       1017
#define IDC_ABOUT_OWLABEL   1018
#define IDC_ABOUT_OWURL     1019

/* Context menu of the key/value lists */
#define IDM_REGEDIT         2001
#define IDM_COPYKEY         2002
#define IDM_FILEPROPS       2004
#define IDM_COPYPATH        2005

/* System menu of the main sheet: a multiple of 16 below 0xF000 (the low
 * four bits of WM_SYSCOMMAND belong to Windows) */
#define IDM_SYS_ASKSHARES   0x0110
#define IDM_SYS_ABOUT       0x0120

/* Strings. All UI text lives in the STRINGTABLE; dialog templates carry
 * empty captions that the code fills in at WM_INITDIALOG. */
#define IDS_APPNAME         1
#define IDS_CLOSE           2
#define IDS_PAGE_DIAG       3
#define IDS_BTN_PROPERTIES  4
#define IDS_BTN_REFRESH     5
#define IDS_BTN_REPORT      6
#define IDS_COL_ITEM        7
#define IDS_COL_VALUE       8
#define IDS_TREE_EMPTY      9
#define IDS_REPORT_FILTER   10
#define IDS_REPORT_DEFNAME  11
#define IDS_REPORT_SAVED    12
#define IDS_REPORT_FAILED   13
#define IDS_REPORT_CLIPFAIL 14
#define IDS_USAGE           15
#define IDS_ERR_SHEET       16
#define IDS_ERR_NOMEM       17
#define IDS_BTN_DETAILS     18
#define IDS_COL_CHECK       19
#define IDS_COL_RESULT      20
#define IDS_PROPS_CAPTION   21
#define IDS_RUNNING         22
#define IDS_MENU_REGEDIT    23
#define IDS_MENU_COPYKEY    24
#define IDS_REGNAV_NOSTART  25
#define IDS_REGNAV_PARTIAL  26
#define IDS_REGNAV_NOVALUE  27
#define IDS_REGNAV_FAILED   28
#define IDS_PAGE_ADAPTERS   29
#define IDS_MENU_FILEPROPS  30
#define IDS_MENU_COPYPATH   31
#define IDS_DONE_OK         32
#define IDS_DONE_PROBLEMS   33
#define IDS_ADAPTERS_LABEL  34
#define IDS_FILEPROPS_FAILED 35
#define IDS_BUSY            36
#define IDS_CHECKING        37
#define IDS_HINT_GROUP      38
#define IDS_NO_HINT         39
#define IDS_PAGE_COMPUTERS  40
#define IDS_COMPUTERS_LABEL 41
#define IDS_COL_COMPUTER    42
#define IDS_BTN_OPEN        43
#define IDS_OPEN_FAILED     44
#define IDS_OPEN_NOTREPORT  45
#define IDS_OPEN_NEWER      46
#define IDS_VIEW_CAPTION    47
#define IDS_VIEW_STATUS     48
#define IDS_RUNNING_COMPUTER 49
#define IDS_COMPUTERS_NONE  50
#define IDS_ASK_SHARES      51
#define IDS_ASK_ALWAYS      52
#define IDS_YES             53
#define IDS_NO              54
#define IDS_SYS_ASKSHARES   55
#define IDS_ASKAGAIN_DONE   56
#define IDS_SET_FAILED      57
#define IDS_ASKING          58
#define IDS_SYS_ABOUT       59
#define IDS_ABOUT_TITLE     60
#define IDS_ABOUT_VERSION   61
#define IDS_ABOUT_LABEL     62
#define IDS_OK              63
#define IDS_ABOUT_OWLABEL   64

/* Page titles: IDS_PAGE_BASE + Page (model.h) */
#define IDS_PAGE_BASE       100

#endif
