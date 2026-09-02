/* ============================================================================
 * CAMPUS WI-FI TRAFFIC PATTERN ANALYZER
 * Course: CSA0203 / C Programming
 * ----------------------------------------------------------------------------
 * A menu-driven system to record, analyze and report Wi-Fi access point
 * traffic across a university campus (classrooms, labs, library, hostels,
 * admin buildings).
 *
 * Concepts demonstrated (mapped to Course Outcomes):
 *   CO1 - operators, branching, looping, arrays, strings
 *   CO2 - functions, pointers, recursion, dynamic memory allocation (malloc/realloc)
 *   CO3 - structures, file operations (create/read/update/search across sessions)
 *   CO4 - system-level extension using POSIX threads + mutex synchronization
 *         to simulate concurrent traffic collection from multiple access points
 * ==========================================================================*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <ctype.h>
#include <time.h>

#define DATA_FILE     "wifi_traffic.dat"
#define REPORT_FILE   "traffic_analysis_report.txt"
#define NAME_LEN      30
#define SLOT_LEN      20
#define UNDERUTIL_THRESHOLD_USERS  10   /* below this => underutilized AP */

/* ---------------------------------------------------------------------------
 * STRUCTURE: one traffic record per access point observation
 * -------------------------------------------------------------------------*/
typedef struct {
    int   ap_id;
    char  ap_name[NAME_LEN];      /* e.g. "AP-LIB-01"                     */
    char  location[NAME_LEN];     /* e.g. "Library"                       */
    char  building[NAME_LEN];     /* e.g. "Block-C"                       */
    int   connected_users;
    float data_usage_mb;
    float duration_hours;
    char  time_slot[SLOT_LEN];    /* e.g. "09-11", "11-13", "18-20"       */
} WiFiRecord;

/* ---------------------------------------------------------------------------
 * Dynamic array container (CO2: dynamic memory allocation)
 * -------------------------------------------------------------------------*/
typedef struct {
    WiFiRecord *records;
    int size;
    int capacity;
} RecordStore;

/* Shared store used by both the interactive menu and the threaded demo */
RecordStore store;
pthread_mutex_t store_lock = PTHREAD_MUTEX_INITIALIZER;

/* ============================= UTILITY ==================================*/

void initStore(RecordStore *s, int initial_capacity) {
    s->records = (WiFiRecord *) malloc(sizeof(WiFiRecord) * initial_capacity);
    if (s->records == NULL) {
        printf("Memory allocation failed. Exiting.\n");
        exit(1);
    }
    s->size = 0;
    s->capacity = initial_capacity;
}

void ensureCapacity(RecordStore *s) {
    if (s->size >= s->capacity) {
        s->capacity *= 2;
        WiFiRecord *temp = (WiFiRecord *) realloc(s->records, sizeof(WiFiRecord) * s->capacity);
        if (temp == NULL) {
            printf("Memory reallocation failed.\n");
            exit(1);
        }
        s->records = temp;
        printf("[system] Dynamic memory expanded to hold %d records.\n", s->capacity);
    }
}

void flushInput(void) {
    int c;
    while ((c = getchar()) != '\n' && c != EOF);
}

void toLowerStr(const char *src, char *dst) {
    int i;
    for (i = 0; src[i]; i++) dst[i] = (char) tolower((unsigned char) src[i]);
    dst[i] = '\0';
}

/* ============================= CRUD OPERATIONS ===========================*/

void addRecord(RecordStore *s) {
    ensureCapacity(s);
    WiFiRecord *r = &s->records[s->size];

    printf("\n--- Add New Wi-Fi Traffic Record ---\n");
    printf("Access Point ID: ");
    scanf("%d", &r->ap_id);
    flushInput();

    printf("AP Name (e.g. AP-LIB-01): ");
    fgets(r->ap_name, NAME_LEN, stdin);
    r->ap_name[strcspn(r->ap_name, "\n")] = '\0';

    printf("Location (e.g. Library): ");
    fgets(r->location, NAME_LEN, stdin);
    r->location[strcspn(r->location, "\n")] = '\0';

    printf("Building (e.g. Block-C): ");
    fgets(r->building, NAME_LEN, stdin);
    r->building[strcspn(r->building, "\n")] = '\0';

    printf("Connected Users: ");
    scanf("%d", &r->connected_users);

    printf("Data Usage (MB): ");
    scanf("%f", &r->data_usage_mb);

    printf("Connection Duration (hours): ");
    scanf("%f", &r->duration_hours);
    flushInput();

    printf("Time Slot (e.g. 09-11): ");
    fgets(r->time_slot, SLOT_LEN, stdin);
    r->time_slot[strcspn(r->time_slot, "\n")] = '\0';

    s->size++;
    printf(">> Record added successfully. Total records: %d\n", s->size);
}

/* Linear search on UNSORTED data by AP ID. Returns index or -1. */
int searchLinearByID(RecordStore *s, int ap_id) {
    for (int i = 0; i < s->size; i++) {
        if (s->records[i].ap_id == ap_id) return i;
    }
    return -1;
}

/* Linear search by location substring (string handling, CO1) */
void searchByLocation(RecordStore *s, const char *loc) {
    char lowLoc[NAME_LEN], lowField[NAME_LEN];
    toLowerStr(loc, lowLoc);
    int found = 0;
    printf("\n--- Search Results for location containing '%s' ---\n", loc);
    for (int i = 0; i < s->size; i++) {
        toLowerStr(s->records[i].location, lowField);
        if (strstr(lowField, lowLoc) != NULL) {
            printf("AP #%d | %-12s | %-10s | Users:%3d | Usage:%7.2f MB | Slot:%s\n",
                   s->records[i].ap_id, s->records[i].ap_name, s->records[i].location,
                   s->records[i].connected_users, s->records[i].data_usage_mb,
                   s->records[i].time_slot);
            found = 1;
        }
    }
    if (!found) printf("No matching records found.\n");
}

/* Binary search REQUIRES the array to be sorted by ap_id beforehand. */
int searchBinaryByID(RecordStore *s, int ap_id) {
    int low = 0, high = s->size - 1;
    while (low <= high) {
        int mid = (low + high) / 2;
        if (s->records[mid].ap_id == ap_id) return mid;
        else if (s->records[mid].ap_id < ap_id) low = mid + 1;
        else high = mid - 1;
    }
    return -1;
}

void modifyRecord(RecordStore *s) {
    int id, idx;
    printf("Enter Access Point ID to modify: ");
    scanf("%d", &id);
    flushInput();

    idx = searchLinearByID(s, id);
    if (idx == -1) {
        printf("Record with AP ID %d not found.\n", id);
        return;
    }

    WiFiRecord *r = &s->records[idx];
    printf("Current: Users=%d, Usage=%.2f MB, Duration=%.2f hrs, Slot=%s\n",
           r->connected_users, r->data_usage_mb, r->duration_hours, r->time_slot);

    printf("New Connected Users: ");
    scanf("%d", &r->connected_users);
    printf("New Data Usage (MB): ");
    scanf("%f", &r->data_usage_mb);
    printf("New Duration (hours): ");
    scanf("%f", &r->duration_hours);
    flushInput();
    printf("New Time Slot: ");
    fgets(r->time_slot, SLOT_LEN, stdin);
    r->time_slot[strcspn(r->time_slot, "\n")] = '\0';

    printf(">> Record updated.\n");
}

void displayAll(RecordStore *s) {
    if (s->size == 0) {
        printf("No records to display.\n");
        return;
    }
    printf("\n%-4s %-12s %-12s %-10s %-6s %-10s %-8s %-8s\n",
           "ID", "AP Name", "Location", "Building", "Users", "Data(MB)", "Dur(hr)", "Slot");
    printf("---------------------------------------------------------------------------\n");
    for (int i = 0; i < s->size; i++) {
        WiFiRecord *r = &s->records[i];
        printf("%-4d %-12s %-12s %-10s %-6d %-10.2f %-8.2f %-8s\n",
               r->ap_id, r->ap_name, r->location, r->building,
               r->connected_users, r->data_usage_mb, r->duration_hours, r->time_slot);
    }
}

/* ============================= SORTING ===================================*/

/* Bubble sort by connected_users (ascending or descending) - CO2 */
void bubbleSortByUsers(RecordStore *s, int descending) {
    for (int i = 0; i < s->size - 1; i++) {
        for (int j = 0; j < s->size - 1 - i; j++) {
            int cond = descending
                ? (s->records[j].connected_users < s->records[j + 1].connected_users)
                : (s->records[j].connected_users > s->records[j + 1].connected_users);
            if (cond) {
                WiFiRecord temp = s->records[j];
                s->records[j] = s->records[j + 1];
                s->records[j + 1] = temp;
            }
        }
    }
}

/* Quicksort by data_usage_mb (descending) - used to rank APs by traffic volume */
void swapRec(WiFiRecord *a, WiFiRecord *b) {
    WiFiRecord t = *a; *a = *b; *b = t;
}

int partitionByUsage(WiFiRecord arr[], int low, int high) {
    float pivot = arr[high].data_usage_mb;
    int i = low - 1;
    for (int j = low; j < high; j++) {
        if (arr[j].data_usage_mb > pivot) { /* descending order */
            i++;
            swapRec(&arr[i], &arr[j]);
        }
    }
    swapRec(&arr[i + 1], &arr[high]);
    return i + 1;
}

void quickSortByUsage(WiFiRecord arr[], int low, int high) {
    if (low < high) {
        int pi = partitionByUsage(arr, low, high);
        quickSortByUsage(arr, low, pi - 1);   /* recursion - CO2 */
        quickSortByUsage(arr, pi + 1, high);
    }
}

/* Sort by ap_id ascending - required before binary search */
void sortByID(RecordStore *s) {
    for (int i = 0; i < s->size - 1; i++) {
        for (int j = 0; j < s->size - 1 - i; j++) {
            if (s->records[j].ap_id > s->records[j + 1].ap_id) {
                swapRec(&s->records[j], &s->records[j + 1]);
            }
        }
    }
}

/* ============================= STATISTICS =================================*/

void computeStatistics(RecordStore *s) {
    if (s->size == 0) {
        printf("No data available for statistics.\n");
        return;
    }

    int total_users = 0;
    float total_usage = 0.0f;
    int peak_idx = 0;           /* AP with highest connected users -> proxy for peak traffic */
    int highest_usage_idx = 0;  /* AP with highest data usage      */

    for (int i = 0; i < s->size; i++) {
        total_users += s->records[i].connected_users;
        total_usage += s->records[i].data_usage_mb;
        if (s->records[i].connected_users > s->records[peak_idx].connected_users)
            peak_idx = i;
        if (s->records[i].data_usage_mb > s->records[highest_usage_idx].data_usage_mb)
            highest_usage_idx = i;
    }

    float avg_usage = total_usage / s->size;

    printf("\n===================== TRAFFIC STATISTICS =====================\n");
    printf("Total Records Analyzed      : %d\n", s->size);
    printf("Total Connected Users       : %d\n", total_users);
    printf("Average Data Usage per AP   : %.2f MB\n", avg_usage);
    printf("Peak Traffic Period (slot)  : %s  (AP #%d - %s, %d users)\n",
           s->records[peak_idx].time_slot, s->records[peak_idx].ap_id,
           s->records[peak_idx].ap_name, s->records[peak_idx].connected_users);
    printf("Highest-Utilized AP         : AP #%d - %s at %s (%.2f MB)\n",
           s->records[highest_usage_idx].ap_id, s->records[highest_usage_idx].ap_name,
           s->records[highest_usage_idx].location, s->records[highest_usage_idx].data_usage_mb);

    printf("\nUnderutilized Access Points (< %d users):\n", UNDERUTIL_THRESHOLD_USERS);
    int any_under = 0;
    for (int i = 0; i < s->size; i++) {
        if (s->records[i].connected_users < UNDERUTIL_THRESHOLD_USERS) {
            printf("  - AP #%d (%s, %s): only %d users, %.2f MB\n",
                   s->records[i].ap_id, s->records[i].ap_name, s->records[i].location,
                   s->records[i].connected_users, s->records[i].data_usage_mb);
            any_under = 1;
        }
    }
    if (!any_under) printf("  None. All access points meet minimum utilization.\n");
    printf("================================================================\n");
}

/* ============================= FILE OPERATIONS ============================*/

void saveToFile(RecordStore *s) {
    FILE *fp = fopen(DATA_FILE, "wb");
    if (!fp) {
        printf("Error: could not open file for writing.\n");
        return;
    }
    fwrite(&s->size, sizeof(int), 1, fp);
    fwrite(s->records, sizeof(WiFiRecord), s->size, fp);
    fclose(fp);
    printf(">> %d records saved to '%s'.\n", s->size, DATA_FILE);
}

void loadFromFile(RecordStore *s) {
    FILE *fp = fopen(DATA_FILE, "rb");
    if (!fp) {
        printf("No existing data file found. Starting with an empty data set.\n");
        return;
    }
    int saved_size;
    fread(&saved_size, sizeof(int), 1, fp);
    for (int i = 0; i < saved_size; i++) {
        ensureCapacity(s);
        fread(&s->records[s->size], sizeof(WiFiRecord), 1, fp);
        s->size++;
    }
    fclose(fp);
    printf(">> %d historical records loaded from '%s'.\n", s->size, DATA_FILE);
}

void generateReport(RecordStore *s) {
    FILE *fp = fopen(REPORT_FILE, "w");
    if (!fp) {
        printf("Error creating report file.\n");
        return;
    }
    int total_users = 0;
    float total_usage = 0.0f;
    fprintf(fp, "===== CAMPUS WI-FI CONSOLIDATED TRAFFIC ANALYSIS REPORT =====\n\n");
    fprintf(fp, "%-4s %-12s %-12s %-6s %-10s %-8s\n",
            "ID", "AP Name", "Location", "Users", "Data(MB)", "Slot");
    for (int i = 0; i < s->size; i++) {
        WiFiRecord *r = &s->records[i];
        total_users += r->connected_users;
        total_usage += r->data_usage_mb;
        fprintf(fp, "%-4d %-12s %-12s %-6d %-10.2f %-8s\n",
                r->ap_id, r->ap_name, r->location, r->connected_users,
                r->data_usage_mb, r->time_slot);
    }
    fprintf(fp, "\nTotal Users: %d\n", total_users);
    if (s->size > 0)
        fprintf(fp, "Average Data Usage: %.2f MB\n", total_usage / s->size);
    fprintf(fp, "\nCongestion Note: Access points with connected_users >= %d are\n"
                "considered high-traffic / candidate for load-balancing;\n"
                "those below %d users are underutilized and could be\n"
                "consolidated or repositioned.\n",
                UNDERUTIL_THRESHOLD_USERS * 3, UNDERUTIL_THRESHOLD_USERS);
    fclose(fp);
    printf(">> Consolidated report written to '%s'.\n", REPORT_FILE);
}

/* ===================== SYSTEM-LEVEL EXTENSION (CO4) ========================
 * Demonstrates concurrent traffic collection using POSIX threads.
 * Each thread simulates one access point independently reporting a live
 * traffic sample; a mutex protects the shared RecordStore from race
 * conditions when multiple "collector" threads append data concurrently.
 * ==========================================================================*/

typedef struct {
    int ap_id;
    const char *ap_name;
    const char *location;
} CollectorArgs;

void *collectorThread(void *arg) {
    CollectorArgs *args = (CollectorArgs *) arg;

    /* Simulate variable network sampling delay */
    usleep((useconds_t) (rand() % 300000));

    WiFiRecord sample;
    sample.ap_id = args->ap_id;
    strncpy(sample.ap_name, args->ap_name, NAME_LEN - 1); sample.ap_name[NAME_LEN-1]='\0';
    strncpy(sample.location, args->location, NAME_LEN - 1); sample.location[NAME_LEN-1]='\0';
    strncpy(sample.building, "Live-Sim", NAME_LEN - 1); sample.building[NAME_LEN-1]='\0';
    sample.connected_users = rand() % 60 + 1;
    sample.data_usage_mb   = (float) (rand() % 5000) / 10.0f;
    sample.duration_hours  = (float) (rand() % 8) + 0.5f;
    strncpy(sample.time_slot, "LIVE", SLOT_LEN - 1); sample.time_slot[SLOT_LEN-1]='\0';

    /* Critical section: protect shared store while appending */
    pthread_mutex_lock(&store_lock);
    ensureCapacity(&store);
    store.records[store.size] = sample;
    store.size++;
    printf("[thread] AP #%d (%s) reported %d users, %.2f MB (collected concurrently)\n",
           sample.ap_id, sample.ap_name, sample.connected_users, sample.data_usage_mb);
    pthread_mutex_unlock(&store_lock);

    return NULL;
}

void runConcurrentCollectionDemo(RecordStore *s) {
    (void) s;
    #define NUM_COLLECTORS 5
    pthread_t threads[NUM_COLLECTORS];
    CollectorArgs args[NUM_COLLECTORS] = {
        {901, "AP-LIB-09", "Library"},
        {902, "AP-HOS-04", "Hostel-B"},
        {903, "AP-CSE-02", "CSE Lab"},
        {904, "AP-ADM-01", "Admin Block"},
        {905, "AP-CLS-07", "Classroom-7"}
    };

    printf("\n--- Launching %d concurrent traffic-collector threads (POSIX pthreads) ---\n",
           NUM_COLLECTORS);
    for (int i = 0; i < NUM_COLLECTORS; i++)
        pthread_create(&threads[i], NULL, collectorThread, &args[i]);

    for (int i = 0; i < NUM_COLLECTORS; i++)
        pthread_join(threads[i], NULL);

    printf(">> All collector threads completed. %d total records now in store.\n", store.size);
    printf(">> Mutex (store_lock) ensured no two threads wrote to the array simultaneously,\n");
    printf(">> preventing race conditions / lost updates during concurrent collection.\n");
}

/* ============================= MENU ========================================*/

void printMenu(void) {
    printf("\n============ CAMPUS WI-FI TRAFFIC PATTERN ANALYZER ============\n");
    printf(" 1. Add Traffic Record\n");
    printf(" 2. Modify Traffic Record\n");
    printf(" 3. Display All Records\n");
    printf(" 4. Linear Search by AP ID (unsorted)\n");
    printf(" 5. Search by Location (string search)\n");
    printf(" 6. Sort by Connected Users (Bubble Sort)\n");
    printf(" 7. Rank Access Points by Data Usage (Quick Sort, descending)\n");
    printf(" 8. Binary Search by AP ID (auto-sorts by ID first)\n");
    printf(" 9. Compute Traffic Statistics\n");
    printf("10. Save Records to File\n");
    printf("11. Load Historical Records from File\n");
    printf("12. Generate Consolidated Traffic Analysis Report\n");
    printf("13. Run Concurrent Traffic Collection Demo (pthreads + mutex)\n");
    printf(" 0. Exit\n");
    printf("Enter choice: ");
}

int main(void) {
    int choice;
    initStore(&store, 4);   /* start small; ensureCapacity() grows it dynamically */
    loadFromFile(&store);   /* CO3: restore historical data across sessions */
    srand((unsigned int) time(NULL));

    do {
        printMenu();
        if (scanf("%d", &choice) != 1) { flushInput(); continue; }
        flushInput();

        switch (choice) {
            case 1: addRecord(&store); break;
            case 2: modifyRecord(&store); break;
            case 3: displayAll(&store); break;
            case 4: {
                int id, idx;
                printf("Enter AP ID: ");
                scanf("%d", &id);
                idx = searchLinearByID(&store, id);
                if (idx == -1) printf("Not found.\n");
                else printf("Found at position %d: %s at %s, %d users\n",
                            idx, store.records[idx].ap_name, store.records[idx].location,
                            store.records[idx].connected_users);
                break;
            }
            case 5: {
                char loc[NAME_LEN];
                printf("Enter location keyword: ");
                fgets(loc, NAME_LEN, stdin);
                loc[strcspn(loc, "\n")] = '\0';
                searchByLocation(&store, loc);
                break;
            }
            case 6: {
                int d;
                printf("Sort order (1=Descending / 0=Ascending): ");
                scanf("%d", &d);
                bubbleSortByUsers(&store, d);
                printf(">> Sorted by connected users.\n");
                displayAll(&store);
                break;
            }
            case 7:
                quickSortByUsage(store.records, 0, store.size - 1);
                printf(">> Access points ranked by data usage (highest first):\n");
                displayAll(&store);
                break;
            case 8: {
                int id, idx;
                sortByID(&store);
                printf("Enter AP ID: ");
                scanf("%d", &id);
                idx = searchBinaryByID(&store, id);
                if (idx == -1) printf("Not found.\n");
                else printf("Found at position %d: %s, %d users, %.2f MB\n",
                            idx, store.records[idx].ap_name,
                            store.records[idx].connected_users, store.records[idx].data_usage_mb);
                break;
            }
            case 9: computeStatistics(&store); break;
            case 10: saveToFile(&store); break;
            case 11: loadFromFile(&store); break;
            case 12: generateReport(&store); break;
            case 13: runConcurrentCollectionDemo(&store); break;
            case 0: printf("Saving before exit...\n"); saveToFile(&store); printf("Goodbye.\n"); break;
            default: printf("Invalid choice. Try again.\n");
        }
    } while (choice != 0);

    free(store.records);
    return 0;
}

