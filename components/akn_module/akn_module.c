/*
 * akn_module.c — the module service's target port (akn_module.h): binds
 * the pure core to akn_module_transport and runs the polling task. It cannot
 * live on esp_timer: a bus call may block for its timeout. Target-only.
 */
#include "akn_module.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "module_core.h"
#include "sdkconfig.h"
#include "akn_event.h"
#include "akn_log.h"
#include "akn_board.h"
#include "akn_module_transport.h"

#define MODULE_CORE 0 /* the UI task runs on core 1 */

_Static_assert(AKN_MODULE_SLOTS == AKN_BOARD_MODULE_SLOTS, "one entry per board slot");

static module_core_t s_core;
static StackType_t s_stack[CONFIG_AKN_MODULE_TASK_STACK / sizeof(StackType_t)];
static StaticTask_t s_tcb;
static StaticSemaphore_t s_lock_buf;
static SemaphoreHandle_t s_lock;
static uint32_t s_logged_caps;

static akn_err_t io_probe(void *ctx, uint8_t addr)
{
    (void)ctx;
    return akn_module_transport_probe(addr, CONFIG_AKN_MODULE_I2C_TIMEOUT_MS);
}

static akn_err_t io_read(void *ctx, uint8_t addr, uint8_t off, uint8_t *buf, size_t len)
{
    (void)ctx;
    return akn_module_transport_read(addr, off, buf, len, CONFIG_AKN_MODULE_I2C_TIMEOUT_MS);
}

static void io_lock(void *ctx)
{
    (void)ctx;
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void io_unlock(void *ctx)
{
    (void)ctx;
    (void)xSemaphoreGive(s_lock);
}

static const module_io_t k_io = {io_probe, io_read, io_lock, io_unlock, NULL};

static void log_slot(const akn_module_entry_t *e)
{
    switch (e->state) {
        case AKN_MODULE_ABSENT:
            AKN_LOGI("module", "slot %u no id", (unsigned)e->slot);
            break;
        case AKN_MODULE_KNOWN:
            AKN_LOGI("module", "slot %u %s id=0x%04x rev=%u caps=0x%08x", (unsigned)e->slot,
                       e->name, (unsigned)e->id, (unsigned)e->rev, (unsigned)e->declared);
            break;
        case AKN_MODULE_GENERIC:
            AKN_LOGW("module", "slot %u generic (%s)", (unsigned)e->slot,
                       e->unsupported ? "unsupported caps" : module_desc_result_str(e->why));
            break;
        case AKN_MODULE_CONFLICT:
            AKN_LOGW("module", "slot %u conflict %s", (unsigned)e->slot, e->name);
            break;
    }
}

static void publish_change(void)
{
    uint32_t caps = module_core_caps(&s_core);
    if (caps != s_logged_caps) {
        s_logged_caps = caps;
        AKN_LOGI("module", "caps 0x%08x", (unsigned)caps);
    }
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_MODULE;
    (void)akn_event_publish(&e);
}

static void log_all(void)
{
    akn_module_entry_t list[AKN_MODULE_SLOTS];
    (void)module_core_list(&s_core, list, AKN_MODULE_SLOTS);
    for (size_t i = 0; i < AKN_MODULE_SLOTS; i++) {
        log_slot(&list[i]);
    }
}

static void module_task(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(CONFIG_AKN_MODULE_POLL_MS));
        uint32_t changed = module_core_tick(&s_core);
        if (changed != 0) {
            akn_module_entry_t list[AKN_MODULE_SLOTS];
            (void)module_core_list(&s_core, list, AKN_MODULE_SLOTS);
            for (size_t i = 0; i < AKN_MODULE_SLOTS; i++) {
                if ((changed & (UINT32_C(1) << i)) != 0) {
                    log_slot(&list[i]);
                }
            }
            publish_change();
        }
    }
}

akn_err_t akn_module_init(void)
{
    if (s_lock != NULL) {
        return AKN_ERR_STATE;
    }
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
    module_wiring_t wires[AKN_MODULE_SLOTS];
    for (size_t i = 0; i < AKN_MODULE_SLOTS; i++) {
        const akn_board_module_slot_t *b = &akn_board_pins()->module[i];
        wires[i] = (module_wiring_t){b->eeprom_addr, b->cs, b->irq0, b->irq1};
    }
    module_core_init(&s_core, &k_io, wires, AKN_MODULE_SLOTS);
    akn_err_t err = akn_module_transport_open();
    if (err != AKN_OK) {
        AKN_LOGI("module", "not fitted (%s)", akn_err_str(err));
        log_all();
        return AKN_OK;
    }
    /* Two rounds: a descriptor is accepted after two identical reads. */
    (void)module_core_tick(&s_core);
    (void)module_core_tick(&s_core);
    log_all();
    if (xTaskCreateStaticPinnedToCore(
            module_task, "akn_module", (uint32_t)(sizeof s_stack / sizeof s_stack[0]), NULL,
            CONFIG_AKN_MODULE_TASK_PRIO, s_stack, &s_tcb, MODULE_CORE) == NULL) {
        return AKN_ERR_NO_MEM;
    }
    return AKN_OK;
}

size_t akn_module_list(akn_module_entry_t *out, size_t max)
{
    return s_lock != NULL ? module_core_list(&s_core, out, max) : 0;
}

uint32_t akn_module_caps(void)
{
    return s_lock != NULL ? module_core_caps(&s_core) : 0;
}

void akn_module_confirm(uint32_t caps, bool present)
{
    if (s_lock != NULL && module_core_confirm(&s_core, caps, present)) {
        publish_change();
    }
}

void akn_module_provide(akn_module_kind_t kind, const char *name, uint32_t caps)
{
    if (s_lock != NULL) {
        module_core_provide(&s_core, kind, name, caps);
    }
}

akn_err_t akn_module_claim(uint8_t slot, uint32_t caps, const char *owner,
                               akn_module_lease_t *out)
{
    if (s_lock == NULL) {
        return AKN_ERR_STATE;
    }
    akn_err_t err = module_core_claim(&s_core, slot, caps, owner, out);
    if (err == AKN_OK) {
        AKN_LOGI("module", "slot %u claimed by %s", (unsigned)slot, owner);
    }
    return err;
}

void akn_module_release(const akn_module_lease_t *l)
{
    if (s_lock != NULL) {
        module_core_release(&s_core, l);
    }
}

bool akn_module_lease_valid(const akn_module_lease_t *l)
{
    return s_lock != NULL && module_core_lease_valid(&s_core, l);
}

akn_err_t akn_module_lease_pins(const akn_module_lease_t *l, int *cs, int *irq0, int *irq1)
{
    return s_lock != NULL ? module_core_lease_pins(&s_core, l, cs, irq0, irq1) : AKN_ERR_STATE;
}
