// FreeRTOS's kernel as a debugger sees it, without its scheduler, for QEMU's
// mps2-an385 (tests/drive/boards.py, test_rtos): its structures with
// FreeRTOS 10's names and shapes, its lists and queue registry as tasks.c
// and queue.c keep them, filled in by main as a running kernel would have
// left them. Four tasks (blink running; uart waiting to receive from rx;
// logger suspended; IDLE ready), a queue and a mutex blink holds. Built with
// LIVE (tests/drive/rtoslive.py) it goes on as a kernel would: a tick each
// millisecond, of every ten of them six blink's, three uart's (sent a
// message, then waiting for the next) and one IDLE's, their run time
// counted. Built with UNCOUNTED too, it is not.
typedef unsigned int u32;
typedef u32 TickType_t, UBaseType_t, StackType_t;
typedef int BaseType_t;
extern u32 _estack, _sbss, _ebss;
void reset(void);
__attribute__((section(".vectors"), used)) void (*const vectors[])(void) = {(void (*)(void))&_estack, reset};

struct xLIST;
struct xLIST_ITEM {
    TickType_t xItemValue;
    struct xLIST_ITEM *pxNext, *pxPrevious;
    void *pvOwner;
    struct xLIST *pxContainer;
};
typedef struct xLIST_ITEM ListItem_t;
struct xMINI_LIST_ITEM {
    TickType_t xItemValue;
    struct xLIST_ITEM *pxNext, *pxPrevious;
};
typedef struct xMINI_LIST_ITEM MiniListItem_t;
typedef struct xLIST {
    UBaseType_t uxNumberOfItems;
    ListItem_t *pxIndex;
    MiniListItem_t xListEnd;
} List_t;
typedef struct tskTaskControlBlock {
    volatile StackType_t *pxTopOfStack;
    ListItem_t xStateListItem;
    ListItem_t xEventListItem;
    UBaseType_t uxPriority;
    StackType_t *pxStack;
    char pcTaskName[16];
    StackType_t *pxEndOfStack;
    UBaseType_t uxBasePriority;
    UBaseType_t uxMutexesHeld;
    volatile u32 ulNotifiedValue[1];
    volatile unsigned char ucNotifyState[1];
#if defined LIVE && !defined UNCOUNTED
    u32 ulRunTimeCounter;
#endif
} tskTCB;
typedef tskTCB TCB_t;
typedef struct QueuePointers {
    char *pcTail, *pcReadFrom;
} QueuePointers_t;
typedef struct SemaphoreData {
    struct tskTaskControlBlock *xMutexHolder;
    UBaseType_t uxRecursiveCallCount;
} SemaphoreData_t;
typedef struct QueueDefinition {
    char *pcHead, *pcWriteTo;
    union {
        QueuePointers_t xQueue;
        SemaphoreData_t xSemaphore;
    } u;
    List_t xTasksWaitingToSend, xTasksWaitingToReceive;
    volatile UBaseType_t uxMessagesWaiting;
    UBaseType_t uxLength, uxItemSize;
    volatile signed char cRxLock, cTxLock;
} xQUEUE;
typedef xQUEUE Queue_t;
typedef struct QUEUE_REGISTRY_ITEM {
    const char *pcQueueName;
    Queue_t *xHandle;
} xQueueRegistryItem;
typedef xQueueRegistryItem QueueRegistryItem_t;

// (tasks.c's, static as there; queue.c's registry, not.)
static TCB_t *volatile pxCurrentTCB;
static List_t pxReadyTasksLists[5];
static List_t xDelayedTaskList1, xDelayedTaskList2, xSuspendedTaskList, xTasksWaitingTermination, xPendingReadyList;
static volatile TickType_t xTickCount;
static volatile BaseType_t xSchedulerRunning;
QueueRegistryItem_t xQueueRegistry[4];

// (heap_4.c's, static as there: a 1 KB heap, a block of 256 B given out,
// then two free ones and the end marker.)
typedef struct A_BLOCK_LINK {
    struct A_BLOCK_LINK *pxNextFreeBlock;
    u32 xBlockSize;
} BlockLink_t;
static unsigned char ucHeap[1024] __attribute__((aligned(8)));
static BlockLink_t xStart, *pxEnd;
static u32 xFreeBytesRemaining, xMinimumEverFreeBytesRemaining, xNumberOfSuccessfulAllocations, xNumberOfSuccessfulFrees;

static TCB_t tcbs[4];
static StackType_t stacks[4][64];
static Queue_t queues[2];
static char storage[32];

static void list_init(List_t *l) {
    l->pxIndex = (ListItem_t *)&l->xListEnd;
    l->xListEnd.xItemValue = 0xFFFFFFFF;
    l->xListEnd.pxNext = l->xListEnd.pxPrevious = (ListItem_t *)&l->xListEnd;
    l->uxNumberOfItems = 0;
}

static void list_insert_end(List_t *l, ListItem_t *i) {
    ListItem_t *end = (ListItem_t *)&l->xListEnd;
    i->pxNext = end;
    i->pxPrevious = end->pxPrevious;
    end->pxPrevious->pxNext = i;
    end->pxPrevious = i;
    i->pxContainer = l;
    ++l->uxNumberOfItems;
}

static TCB_t *task(int n, const char *name, UBaseType_t prio, u32 used_words, List_t *in) {
    TCB_t *t = &tcbs[n];
    for (int i = 0; i < 64; ++i) stacks[n][i] = i < 64 - (int)used_words ? 0xA5A5A5A5 : 0x11111111;
    t->pxStack = stacks[n];
    t->pxEndOfStack = &stacks[n][63];
    t->pxTopOfStack = &stacks[n][64 - used_words / 2];
    t->uxPriority = t->uxBasePriority = prio;
    for (int i = 0; i < 15 && name[i]; ++i) t->pcTaskName[i] = name[i];
    t->xStateListItem.pvOwner = t->xEventListItem.pvOwner = t;
    list_insert_end(in, &t->xStateListItem);
    return t;
}

#ifdef LIVE
static volatile UBaseType_t uxCurrentNumberOfTasks = 4;

static void list_remove(ListItem_t *i) {
    i->pxNext->pxPrevious = i->pxPrevious;
    i->pxPrevious->pxNext = i->pxNext;
    --i->pxContainer->uxNumberOfItems;
    i->pxContainer = 0;
}

static void run(TCB_t *t, u32 ticks) {
    pxCurrentTCB = t;
    for (u32 i = 0; i < ticks; ++i) {
        while (!(*(volatile u32 *)0xE000E010 & 1u << 16)) {  // (SysTick's COUNTFLAG)
        }
        ++xTickCount;
#ifndef UNCOUNTED
        t->ulRunTimeCounter += 25;
#endif
    }
}

static void live(TCB_t *idle, TCB_t *blink, TCB_t *uart, Queue_t *rx) {
    *(volatile u32 *)0xE000E014 = 25000 - 1;  // (SysTick, a millisecond at 25 MHz)
    *(volatile u32 *)0xE000E010 = 5;
    uxCurrentNumberOfTasks = 4;
    for (;;) {
        run(blink, 6);
        rx->uxMessagesWaiting = 1;
        list_remove(&uart->xEventListItem);
        list_remove(&uart->xStateListItem);
        list_insert_end(&pxReadyTasksLists[3], &uart->xStateListItem);
        run(uart, 3);
        rx->uxMessagesWaiting = 0;
        list_insert_end(&rx->xTasksWaitingToReceive, &uart->xEventListItem);
        list_remove(&uart->xStateListItem);
        list_insert_end(&xDelayedTaskList1, &uart->xStateListItem);
        run(idle, 1);
    }
}
#endif

static Queue_t *queue(int n, const char *name, char *head, UBaseType_t length, UBaseType_t item) {
    Queue_t *q = &queues[n];
    q->pcHead = q->pcWriteTo = head;
    q->uxLength = length, q->uxItemSize = item;
    list_init(&q->xTasksWaitingToSend);
    list_init(&q->xTasksWaitingToReceive);
    xQueueRegistry[n].pcQueueName = name;
    xQueueRegistry[n].xHandle = q;
    return q;
}

// The idle task's function, which returns nowhere: its return address is the
// port's trap for one that does (gdb, which looks a return address up a byte
// back, has it in the function before that).
static void idle_task(void *p) {
    (void)p;
    for (;;) {
    }
}
__attribute__((noinline, used)) static void before_it(void) { ++xTickCount; }
__attribute__((noinline, used)) static void prvTaskExitError(void) {
    for (;;) {
    }
}

int main(void) {
    for (int i = 0; i < 5; ++i) list_init(&pxReadyTasksLists[i]);
    list_init(&xDelayedTaskList1), list_init(&xDelayedTaskList2), list_init(&xSuspendedTaskList);
    list_init(&xTasksWaitingTermination), list_init(&xPendingReadyList);
    TCB_t *idle = task(0, "IDLE", 0, 32, &pxReadyTasksLists[0]);
    // (What the port saves as it is switched out: r4 to r11, then the exception's r0 to r3, r12, lr, pc, xPSR.)
    StackType_t *saved = (StackType_t *)idle->pxTopOfStack;
    saved[13] = (u32)prvTaskExitError, saved[14] = (u32)idle_task & ~1u, saved[15] = 0x01000000;
    TCB_t *blink = task(1, "blink", 2, 20, &pxReadyTasksLists[2]);
    TCB_t *uart = task(2, "uart", 3, 12, &xDelayedTaskList1);
    task(3, "logger", 1, 8, &xSuspendedTaskList);
    Queue_t *rx = queue(0, "rx", storage, 4, 8);
    Queue_t *lock = queue(1, "lock", 0, 1, 0);
    lock->u.xSemaphore.xMutexHolder = blink;
    list_insert_end(&rx->xTasksWaitingToReceive, &uart->xEventListItem);
    BlockLink_t *used = (BlockLink_t *)ucHeap, *a = (BlockLink_t *)(ucHeap + 256), *b = (BlockLink_t *)(ucHeap + 512);
    pxEnd = (BlockLink_t *)(ucHeap + 1024 - 8);
    used->xBlockSize = 256 | 0x80000000u, used->pxNextFreeBlock = 0;
    a->xBlockSize = 128, a->pxNextFreeBlock = b;
    b->xBlockSize = 504, b->pxNextFreeBlock = pxEnd;
    pxEnd->xBlockSize = 0, pxEnd->pxNextFreeBlock = 0;
    xStart.pxNextFreeBlock = a;
    xFreeBytesRemaining = 632, xMinimumEverFreeBytesRemaining = 400;
    xNumberOfSuccessfulAllocations = 3, xNumberOfSuccessfulFrees = 1;
    pxCurrentTCB = blink;
    xTickCount = 1234;
    xSchedulerRunning = 1;
#ifdef LIVE
    live(idle, blink, uart, rx);
#endif
    (void)idle;
    for (;;) ++xTickCount;  // (the kernel's state is set: break here)
}

void reset(void) {
    for (u32 *p = &_sbss; p < &_ebss; ++p) *p = 0;
    main();
}
