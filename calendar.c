/*
 * Calendar and Reminder Manager  (C-119, PPS Hackathon)
 * -----------------------------------------------------
 * A command-line calendar that remembers events.
 *
 * Features
 *   1) Month grid with event days marked (coloured)
 *   2) Add an event with date, time and title
 *   3) Repeat options: none / daily / weekly / monthly
 *   4) Today's agenda and this week's agenda
 *   5) Edit and delete events
 *   6) Everything saved in a file (calendar.txt)
 *   +  Level up: warns about overlapping events
 *
 * Uses: time.h, structures, file handling.
 *
 * Build:  gcc calendar.c -o calendar
 * Run:    ./calendar        (Windows: calendar.exe)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

#define MAX_EVENTS 500
#define TITLE_LEN  64
#define DATA_FILE  "calendar.txt"

/* ---------- ANSI colours ---------- */
#define RESET   "\033[0m"
#define BOLD    "\033[1m"
#define DIM     "\033[2m"
#define RED     "\033[31m"
#define GREEN   "\033[32m"
#define YELLOW  "\033[33m"
#define CYAN    "\033[36m"
#define B_CYAN  "\033[1;36m"
#define B_YEL   "\033[1;33m"
#define B_RED   "\033[1;31m"
#define B_GREEN "\033[1;32m"
#define TODAY_BG   "\033[1;97;42m"   /* white on green  */
#define OVERLAP_BG "\033[1;97;41m"   /* white on red    */

enum { REP_NONE = 0, REP_DAILY, REP_WEEKLY, REP_MONTHLY };

static const char *REP_NAME[] = { "once", "daily", "weekly", "monthly" };
static const char *DAY_NAME[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };

/* ---------- Event structure ---------- */
typedef struct {
    int  id;
    int  year, month, day;     /* first date of the event          */
    int  hour, min;            /* start time (24h)                 */
    int  duration;             /* minutes                          */
    int  repeat;               /* REP_*                            */
    char title[TITLE_LEN];
} Event;

static Event events[MAX_EVENTS];
static int   event_count = 0;
static int   next_id = 1;

/* ===================================================================
 *  Date helpers
 * =================================================================== */
static int is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

static int days_in_month(int y, int m)
{
    static const int d[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return (m == 2 && is_leap(y)) ? 29 : d[m - 1];
}

static int valid_date(int y, int m, int d)
{
    return y >= 1970 && y <= 2100 && m >= 1 && m <= 12 &&
           d >= 1 && d <= days_in_month(y, m);
}

/* Days since 1970-01-01 (civil calendar algorithm). */
static long day_number(int y, int m, int d)
{
    long era;
    unsigned yoe, doy, doe;
    if (m <= 2) y--;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = (unsigned)(y - era * 400);
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097L + (long)doe - 719468L;
}

/* 0 = Sunday ... 6 = Saturday (1970-01-01 was a Thursday) */
static int weekday_of(int y, int m, int d)
{
    long n = (day_number(y, m, d) + 4) % 7;
    return (int)(n < 0 ? n + 7 : n);
}

static void get_today(int *y, int *m, int *d)
{
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    *y = t->tm_year + 1900;
    *m = t->tm_mon + 1;
    *d = t->tm_mday;
}

/* Add n days (may be negative) using mktime from time.h. */
static void add_days(int *y, int *m, int *d, int n)
{
    struct tm t;
    memset(&t, 0, sizeof t);
    t.tm_year = *y - 1900;
    t.tm_mon  = *m - 1;
    t.tm_mday = *d + n;
    t.tm_hour = 12;
    t.tm_isdst = -1;
    mktime(&t);
    *y = t.tm_year + 1900;
    *m = t.tm_mon + 1;
    *d = t.tm_mday;
}

static void month_title(int y, int m, char *out, size_t size)
{
    struct tm t;
    memset(&t, 0, sizeof t);
    t.tm_year = y - 1900;
    t.tm_mon  = m - 1;
    t.tm_mday = 1;
    t.tm_hour = 12;
    mktime(&t);
    strftime(out, size, "%B %Y", &t);
}

static void date_label(int y, int m, int d, char *out, size_t size)
{
    struct tm t;
    memset(&t, 0, sizeof t);
    t.tm_year = y - 1900;
    t.tm_mon  = m - 1;
    t.tm_mday = d;
    t.tm_hour = 12;
    mktime(&t);
    strftime(out, size, "%a %d %b %Y", &t);
}

/* ===================================================================
 *  Event logic
 * =================================================================== */

/* Does event e happen on the date y-m-d ? */
static int occurs_on(const Event *e, int y, int m, int d)
{
    long t = day_number(y, m, d);
    long s = day_number(e->year, e->month, e->day);
    if (t < s) return 0;

    switch (e->repeat) {
    case REP_NONE:    return t == s;
    case REP_DAILY:   return 1;
    case REP_WEEKLY:  return (t - s) % 7 == 0;
    case REP_MONTHLY:
        if (d == e->day) return 1;
        /* e.g. event on 31st -> falls on last day of shorter months */
        return e->day > days_in_month(y, m) && d == days_in_month(y, m);
    }
    return 0;
}

static int times_overlap(const Event *a, const Event *b)
{
    int a0 = a->hour * 60 + a->min, a1 = a0 + a->duration;
    int b0 = b->hour * 60 + b->min, b1 = b0 + b->duration;
    return a0 < b1 && b0 < a1;
}

/* Collect indexes of events on a date, sorted by start time. */
static int events_on(int y, int m, int d, int idx[])
{
    int n = 0, i, j;
    for (i = 0; i < event_count; i++)
        if (occurs_on(&events[i], y, m, d)) idx[n++] = i;

    for (i = 1; i < n; i++) {               /* insertion sort */
        int key = idx[i];
        int kt = events[key].hour * 60 + events[key].min;
        j = i - 1;
        while (j >= 0 && events[idx[j]].hour * 60 + events[idx[j]].min > kt) {
            idx[j + 1] = idx[j];
            j--;
        }
        idx[j + 1] = key;
    }
    return n;
}

/* Is event index k overlapping with any other event on that date? */
static int is_overlapping(const int idx[], int n, int k)
{
    int i;
    for (i = 0; i < n; i++)
        if (i != k && times_overlap(&events[idx[i]], &events[idx[k]]))
            return 1;
    return 0;
}

static int day_has_overlap(int y, int m, int d)
{
    int idx[MAX_EVENTS], n = events_on(y, m, d, idx), i;
    for (i = 0; i < n; i++)
        if (is_overlapping(idx, n, i)) return 1;
    return 0;
}

/*
 * Check a candidate event against the stored ones over the next year
 * (or just its own day if it does not repeat). Prints up to 5 clashes.
 * Returns the number of clashes found.
 */
static int check_conflicts(const Event *ne, int skip_id)
{
    int found = 0, span = (ne->repeat == REP_NONE) ? 1 : 366, k, i;

    for (k = 0; k < span; k++) {
        int y = ne->year, m = ne->month, d = ne->day;
        add_days(&y, &m, &d, k);
        if (!occurs_on(ne, y, m, d)) continue;

        for (i = 0; i < event_count; i++) {
            if (events[i].id == skip_id) continue;
            if (occurs_on(&events[i], y, m, d) && times_overlap(ne, &events[i])) {
                if (found < 5) {
                    char lbl[32];
                    date_label(y, m, d, lbl, sizeof lbl);
                    printf(B_RED "  ! Overlaps with \"%s\" (%02d:%02d, %d min) on %s\n" RESET,
                           events[i].title, events[i].hour, events[i].min,
                           events[i].duration, lbl);
                }
                found++;
            }
        }
    }
    if (found > 5) printf(B_RED "  ! ...and %d more clash(es).\n" RESET, found - 5);
    return found;
}

/* ===================================================================
 *  File handling
 * =================================================================== */
static void save_events(void)
{
    FILE *fp = fopen(DATA_FILE, "w");
    int i;
    if (!fp) { printf(B_RED "Could not write %s\n" RESET, DATA_FILE); return; }
    for (i = 0; i < event_count; i++) {
        Event *e = &events[i];
        fprintf(fp, "%d|%d|%d|%d|%d|%d|%d|%d|%s\n",
                e->id, e->year, e->month, e->day, e->hour, e->min,
                e->duration, e->repeat, e->title);
    }
    fclose(fp);
}

static void load_events(void)
{
    FILE *fp = fopen(DATA_FILE, "r");
    char line[256];
    if (!fp) return;                         /* first run: no file yet */

    while (event_count < MAX_EVENTS && fgets(line, sizeof line, fp)) {
        Event e;
        memset(&e, 0, sizeof e);
        if (sscanf(line, "%d|%d|%d|%d|%d|%d|%d|%d|%63[^\n]",
                   &e.id, &e.year, &e.month, &e.day, &e.hour, &e.min,
                   &e.duration, &e.repeat, e.title) == 9 &&
            valid_date(e.year, e.month, e.day)) {
            events[event_count++] = e;
            if (e.id >= next_id) next_id = e.id + 1;
        }
    }
    fclose(fp);
}

/* ===================================================================
 *  Input helpers
 * =================================================================== */
static void read_line(const char *prompt, char *buf, size_t size)
{
    size_t n;
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(buf, (int)size, stdin)) {     /* EOF / Ctrl-D */
        printf("\n");
        exit(0);
    }
    n = strlen(buf);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
}

static int find_index(int id)
{
    int i;
    for (i = 0; i < event_count; i++)
        if (events[i].id == id) return i;
    return -1;
}

static void ask_date(Event *e, int editing)
{
    char buf[64];
    int y, m, d;
    for (;;) {
        read_line(editing ? "Date DD-MM-YYYY (Enter = keep): "
                          : "Date DD-MM-YYYY (Enter = today): ", buf, sizeof buf);
        if (buf[0] == '\0') {
            if (editing) return;
            get_today(&y, &m, &d);
            e->year = y; e->month = m; e->day = d;
            return;
        }
        if (sscanf(buf, "%d%*[-/.]%d%*[-/.]%d", &d, &m, &y) == 3 && valid_date(y, m, d)) {
            e->year = y; e->month = m; e->day = d;
            return;
        }
        printf(B_RED "Invalid date. Example: 25-12-2026\n" RESET);
    }
}

static void ask_time(Event *e, int editing)
{
    char buf[64];
    int h, mi;
    for (;;) {
        read_line(editing ? "Time HH:MM, 24h (Enter = keep): "
                          : "Time HH:MM, 24h: ", buf, sizeof buf);
        if (buf[0] == '\0' && editing) return;
        if (sscanf(buf, "%d:%d", &h, &mi) == 2 && h >= 0 && h < 24 && mi >= 0 && mi < 60) {
            e->hour = h; e->min = mi;
            return;
        }
        printf(B_RED "Invalid time. Example: 14:30\n" RESET);
    }
}

static void ask_duration(Event *e, int editing)
{
    char buf[64];
    int v;
    for (;;) {
        read_line(editing ? "Duration in minutes (Enter = keep): "
                          : "Duration in minutes (Enter = 60): ", buf, sizeof buf);
        if (buf[0] == '\0') {
            if (!editing) e->duration = 60;
            return;
        }
        if (sscanf(buf, "%d", &v) == 1 && v > 0 && v <= 24 * 60) {
            e->duration = v;
            return;
        }
        printf(B_RED "Enter a number between 1 and 1440.\n" RESET);
    }
}

static void ask_title(Event *e, int editing)
{
    char buf[TITLE_LEN];
    char *p;
    for (;;) {
        read_line(editing ? "Title (Enter = keep): " : "Title: ", buf, sizeof buf);
        if (buf[0] == '\0') {
            if (editing) return;
            printf(B_RED "Title cannot be empty.\n" RESET);
            continue;
        }
        for (p = buf; *p; p++) if (*p == '|') *p = '/';   /* '|' is our separator */
        strcpy(e->title, buf);
        return;
    }
}

static void ask_repeat(Event *e, int editing)
{
    char buf[64];
    int v;
    for (;;) {
        read_line(editing ? "Repeat 0=once 1=daily 2=weekly 3=monthly (Enter = keep): "
                          : "Repeat 0=once 1=daily 2=weekly 3=monthly (Enter = 0): ", buf, sizeof buf);
        if (buf[0] == '\0') {
            if (!editing) e->repeat = REP_NONE;
            return;
        }
        if (sscanf(buf, "%d", &v) == 1 && v >= 0 && v <= 3) {
            e->repeat = v;
            return;
        }
        printf(B_RED "Choose 0, 1, 2 or 3.\n" RESET);
    }
}

/* ===================================================================
 *  Display
 * =================================================================== */
static void print_event_line(int idx[], int n, int k)
{
    Event *e = &events[idx[k]];
    int end = e->hour * 60 + e->min + e->duration;
    printf("    " CYAN "#%-3d" RESET " %02d:%02d-%02d:%02d  " BOLD "%s" RESET,
           e->id, e->hour, e->min, (end / 60) % 24, end % 60, e->title);
    if (e->repeat != REP_NONE) printf(DIM "  (%s)" RESET, REP_NAME[e->repeat]);
    if (is_overlapping(idx, n, k)) printf(B_RED "  [OVERLAP]" RESET);
    printf("\n");
}

static void show_day(int y, int m, int d, int show_empty)
{
    int idx[MAX_EVENTS], n = events_on(y, m, d, idx), k, ty, tm_, td;
    char lbl[32];

    get_today(&ty, &tm_, &td);
    date_label(y, m, d, lbl, sizeof lbl);

    if (n == 0 && !show_empty) return;

    if (y == ty && m == tm_ && d == td)
        printf("  " B_GREEN "%s  (today)" RESET "\n", lbl);
    else
        printf("  " B_CYAN "%s" RESET "\n", lbl);

    if (n == 0) printf("    " DIM "no events" RESET "\n");
    for (k = 0; k < n; k++) print_event_line(idx, n, k);
}

static void show_today(void)
{
    int y, m, d;
    get_today(&y, &m, &d);
    printf("\n" B_YEL "=== Today's Agenda ===" RESET "\n");
    show_day(y, m, d, 1);
}

static void show_week(void)
{
    int y, m, d, i;
    get_today(&y, &m, &d);
    add_days(&y, &m, &d, -weekday_of(y, m, d));   /* back to Sunday */

    printf("\n" B_YEL "=== This Week's Agenda ===" RESET "\n");
    for (i = 0; i < 7; i++) {
        show_day(y, m, d, 1);
        add_days(&y, &m, &d, 1);
    }
}

static void show_month(int y, int m)
{
    char title[48];
    int first = weekday_of(y, m, 1), dim_ = days_in_month(y, m);
    int ty, tm_, td, d, col, i;

    get_today(&ty, &tm_, &td);
    month_title(y, m, title, sizeof title);

    printf("\n  " B_CYAN "%s" RESET "\n", title);
    printf("  ------------------------------------\n  ");
    for (i = 0; i < 7; i++)
        printf("%s%-5s" RESET, i == 0 ? RED : BOLD, DAY_NAME[i]);
    printf("\n  ");

    for (col = 0; col < first; col++) printf("     ");

    for (d = 1; d <= dim_; d++) {
        int idx[MAX_EVENTS];
        int n = events_on(y, m, d, idx);
        int overlap = n > 1 && day_has_overlap(y, m, d);
        int is_today = (y == ty && m == tm_ && d == td);
        char cell[16];
        const char *color = RESET;

        snprintf(cell, sizeof cell, "%2d%c", d, overlap ? '!' : (n ? '*' : ' '));

        if (overlap)             color = OVERLAP_BG;
        else if (is_today)       color = TODAY_BG;
        else if (n > 0)          color = B_YEL;
        else if ((first + d - 1) % 7 == 0) color = RED;

        printf("%s%s" RESET "  ", color, cell);

        if ((first + d) % 7 == 0 && d != dim_) printf("\n  ");
    }
    printf("\n  ------------------------------------\n");
    printf("  " TODAY_BG " 8 " RESET " today   " B_YEL "*" RESET " has events   "
           OVERLAP_BG " ! " RESET " overlapping events\n");

    /* list the month's events under the grid */
    {
        int any = 0;
        printf("\n");
        for (d = 1; d <= dim_; d++) {
            int idx[MAX_EVENTS];
            if (events_on(y, m, d, idx) > 0) { show_day(y, m, d, 0); any = 1; }
        }
        if (!any) printf("  " DIM "No events this month." RESET "\n");
    }
}

static void month_browser(void)
{
    int y, m, d;
    char buf[64];
    get_today(&y, &m, &d);

    for (;;) {
        show_month(y, m);
        read_line("\n[n]ext  [p]rev  [t]oday  [j]ump to MM-YYYY  [q] back: ", buf, sizeof buf);
        if (buf[0] == 'n' || buf[0] == 'N') {
            if (++m > 12) { m = 1; y++; }
        } else if (buf[0] == 'p' || buf[0] == 'P') {
            if (--m < 1) { m = 12; y--; }
        } else if (buf[0] == 't' || buf[0] == 'T') {
            get_today(&y, &m, &d);
        } else if (buf[0] == 'j' || buf[0] == 'J') {
            int mm, yy;
            read_line("Month-Year (MM-YYYY): ", buf, sizeof buf);
            if (sscanf(buf, "%d%*[-/.]%d", &mm, &yy) == 2 && valid_date(yy, mm, 1)) {
                m = mm; y = yy;
            } else printf(B_RED "Invalid month/year.\n" RESET);
        } else if (buf[0] == 'q' || buf[0] == 'Q' || buf[0] == '\0') {
            return;
        }
    }
}

static void list_all(void)
{
    int i;
    printf("\n" B_YEL "=== All Events ===" RESET "\n");
    if (event_count == 0) { printf("  " DIM "No events saved." RESET "\n"); return; }
    for (i = 0; i < event_count; i++) {
        Event *e = &events[i];
        printf("  " CYAN "#%-3d" RESET " %02d-%02d-%04d  %02d:%02d  %3d min  %-8s  " BOLD "%s" RESET "\n",
               e->id, e->day, e->month, e->year, e->hour, e->min,
               e->duration, REP_NAME[e->repeat], e->title);
    }
}

/* ===================================================================
 *  Add / Edit / Delete
 * =================================================================== */
static int confirm(const char *prompt)
{
    char buf[16];
    read_line(prompt, buf, sizeof buf);
    return buf[0] == 'y' || buf[0] == 'Y';
}

static void add_event(void)
{
    Event e;
    if (event_count >= MAX_EVENTS) { printf(B_RED "Calendar is full.\n" RESET); return; }

    memset(&e, 0, sizeof e);
    e.id = next_id;
    printf("\n" B_YEL "=== Add Event ===" RESET "\n");
    ask_title(&e, 0);
    ask_date(&e, 0);
    ask_time(&e, 0);
    ask_duration(&e, 0);
    ask_repeat(&e, 0);

    if (check_conflicts(&e, -1) > 0 && !confirm("Add it anyway? (y/n): ")) {
        printf("Cancelled.\n");
        return;
    }
    events[event_count++] = e;
    next_id++;
    save_events();
    printf(B_GREEN "Event #%d saved.\n" RESET, e.id);
}

static void edit_event(void)
{
    char buf[32];
    int id, i;
    Event e;

    list_all();
    if (event_count == 0) return;
    read_line("\nEvent # to edit (Enter = cancel): ", buf, sizeof buf);
    if (sscanf(buf, "%d", &id) != 1) return;
    i = find_index(id);
    if (i < 0) { printf(B_RED "No event with that number.\n" RESET); return; }

    e = events[i];
    printf("Editing #%d. Press Enter to keep a value.\n", id);
    ask_title(&e, 1);
    ask_date(&e, 1);
    ask_time(&e, 1);
    ask_duration(&e, 1);
    ask_repeat(&e, 1);

    if (check_conflicts(&e, e.id) > 0 && !confirm("Save anyway? (y/n): ")) {
        printf("Edit cancelled.\n");
        return;
    }
    events[i] = e;
    save_events();
    printf(B_GREEN "Event #%d updated.\n" RESET, id);
}

static void delete_event(void)
{
    char buf[32];
    int id, i;

    list_all();
    if (event_count == 0) return;
    read_line("\nEvent # to delete (Enter = cancel): ", buf, sizeof buf);
    if (sscanf(buf, "%d", &id) != 1) return;
    i = find_index(id);
    if (i < 0) { printf(B_RED "No event with that number.\n" RESET); return; }

    printf("Delete \"%s\"", events[i].title);
    if (events[i].repeat != REP_NONE) printf(" and all its repeats");
    printf("?\n");
    if (!confirm("Confirm (y/n): ")) { printf("Cancelled.\n"); return; }

    for (; i < event_count - 1; i++) events[i] = events[i + 1];
    event_count--;
    save_events();
    printf(B_GREEN "Event #%d deleted.\n" RESET, id);
}

/* ===================================================================
 *  Main
 * =================================================================== */
static void enable_ansi(void)
{
#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode))
        SetConsoleMode(h, mode | 0x0004);   /* ENABLE_VIRTUAL_TERMINAL_PROCESSING */
#endif
}

int main(void)
{
    char buf[32];

    enable_ansi();
    load_events();

    printf("\n" B_CYAN "  CALENDAR & REMINDER MANAGER" RESET "\n");
    printf(DIM "  %d event(s) loaded from %s" RESET "\n", event_count, DATA_FILE);
    show_today();

    for (;;) {
        printf("\n" B_YEL "---------------- MENU ----------------" RESET "\n");
        printf("  1. View month calendar\n");
        printf("  2. Add event\n");
        printf("  3. Today's agenda\n");
        printf("  4. This week's agenda\n");
        printf("  5. Edit event\n");
        printf("  6. Delete event\n");
        printf("  7. List all events\n");
        printf("  0. Save & exit\n");
        read_line("Choice: ", buf, sizeof buf);

        switch (buf[0]) {
        case '1': month_browser(); break;
        case '2': add_event();     break;
        case '3': show_today();    break;
        case '4': show_week();     break;
        case '5': edit_event();    break;
        case '6': delete_event();  break;
        case '7': list_all();      break;
        case '0':
            save_events();
            printf("Saved. Goodbye!\n");
            return 0;
        default:
            printf(B_RED "Please choose 0-7.\n" RESET);
        }
    }
}
