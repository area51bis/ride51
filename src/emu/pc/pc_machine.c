/*
 * emu/pc/pc_machine.c - The AT: memory map, port map, wiring, run loop.
 */
#include "emu/pc/pc_machine.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <string.h>

#define ONE_MB    0x100000u

/* ---- Ports ------------------------------------------------------------- */

/* Devices on the port map; the map holds one of these per port. */
enum {
    PORT_NONE, PORT_PIC0, PORT_PIC1, PORT_PIT, PORT_KBC, PORT_SYSTEM_B, PORT_RTC,
    PORT_SYSTEM_A, PORT_POST, PORT_VGA, PORT_DMA, PORT_DMA_PAGE, PORT_SOUND,
    PORT_FPU, PORT_CGA, PORT_MDA, PORT_GAME, PORT_DEVICE_COUNT
};

typedef struct PortRange {
    uint16_t first, last;
    uint8_t  device;
} PortRange;

static const PortRange PORT_RANGES[] = {
    { 0x020, 0x021, PORT_PIC0 },  { 0x040, 0x043, PORT_PIT },  { 0x060, 0x060, PORT_KBC },
    { 0x061, 0x061, PORT_SYSTEM_B }, { 0x064, 0x064, PORT_KBC }, { 0x070, 0x071, PORT_RTC },
    { 0x080, 0x080, PORT_POST },  { 0x092, 0x092, PORT_SYSTEM_A }, { 0x0A0, 0x0A1, PORT_PIC1 },
    { 0x000, 0x00F, PORT_DMA },   { 0x0C0, 0x0DF, PORT_DMA },   { 0x081, 0x08F, PORT_DMA_PAGE },
    { 0x220, 0x22F, PORT_SOUND }, { 0x388, 0x38B, PORT_SOUND }, { 0x0F0, 0x0F1, PORT_FPU },
    { 0x201, 0x201, PORT_GAME },
};

/* The video adapters' ports, by PcVideoAdapter. */
static const PortRange VIDEO_PORTS[PC_VIDEO_ADAPTER_COUNT] = {
    { 0x3B0, 0x3DF, PORT_VGA }, { 0x3B0, 0x3DF, PORT_VGA }, { 0x3D0, 0x3DF, PORT_CGA },
    { 0x3B0, 0x3DF, PORT_VGA }, { 0x3B0, 0x3BF, PORT_MDA }, { 0x3B0, 0x3BF, PORT_MDA },
};

/* The model of the VGA's core each adapter is (unused by the CGA, the MDA
 * and the Hercules). */
static const PcVgaModel VGA_MODELS[PC_VIDEO_ADAPTER_COUNT] = {
    PC_VGA_MODEL_VGA, PC_VGA_MODEL_EGA, PC_VGA_MODEL_VGA, PC_VGA_MODEL_S3,
    PC_VGA_MODEL_VGA, PC_VGA_MODEL_VGA,
};

static void map_ports(PcMachine *m, const PortRange *r)
{
    unsigned port;
    for (port = r->first; port <= r->last; port++) {
        m->port_device[port] = r->device;
    }
}

static void build_port_map(PcMachine *m)
{
    size_t i;
    memset(m->port_device, PORT_NONE, sizeof(m->port_device));
    for (i = 0; i < CORE_ARRAY_COUNT(PORT_RANGES); i++) {
        map_ports(m, &PORT_RANGES[i]);
    }
    map_ports(m, &VIDEO_PORTS[m->video]);
}

bool pc_machine_a20_gate(const PcMachine *m)
{
    return pc_kbc_a20(&m->kbc) || (m->port92 & 0x02);
}

static void update_a20(PcMachine *m)
{
    bool gate = pc_machine_a20_gate(m);
    x86_cpu_set_a20(m->cpu, gate || m->monitor.a20 != NULL);
    if (m->monitor.a20 != NULL) {
        m->monitor.a20(m->monitor.user, gate);
    }
}

static void end_monitor(PcMachine *m)
{
    memset(&m->monitor, 0, sizeof(m->monitor));
    pc_dma_set_remap(&m->dma, NULL, NULL);
}

void pc_machine_set_monitor(PcMachine *m, const PcMonitor *monitor)
{
    end_monitor(m);
    if (monitor != NULL) {
        m->monitor = *monitor;
        pc_dma_set_remap(&m->dma, monitor->dma_address, monitor->user);
    }
    update_a20(m);
}

/* Port 61h: bit 0 timer 2 gate, bit 1 speaker data; reads add the refresh
 * toggle (bit 4) and timer 2's output (bit 5). */
static uint8_t system_b_read(PcMachine *m)
{
    return (uint8_t)((m->port61 & 0x0F) | ((pc_pit_periods(&m->pit, 1) & 1) ? 0x10 : 0) |
                     (pc_pit_out(&m->pit, 2) ? 0x20 : 0));
}

static void system_b_write(PcMachine *m, uint8_t v)
{
    pc_speaker_set_data(&m->speaker, (v & 0x02) != 0);
    m->port61 = v & 0x0F;
    pc_pit_set_gate2(&m->pit, (v & 0x01) != 0);
}

/* Port 92h: bit 1 A20, bit 0 a CPU reset when it goes to 1. */
static void system_a_write(PcMachine *m, uint8_t v)
{
    bool reset = (v & 0x01) && !(m->port92 & 0x01);
    m->port92 = v & 0x03;
    update_a20(m);
    if (reset) {
        pc_machine_reset_cpu(m);
    }
}

/* A read of `port`; with `take` false, only a look (see pc_machine_peek). */
static uint8_t port_read8(PcMachine *m, uint16_t port, bool take)
{
    switch (m->port_device[port]) {
    case PORT_PIC0:     return pc_pic_read(&m->pic, 0, port & 1, take);
    case PORT_PIC1:     return pc_pic_read(&m->pic, 1, port & 1, take);
    case PORT_PIT:      return pc_pit_read(&m->pit, port & 3, take);
    case PORT_KBC:      return pc_kbc_read(&m->kbc, port, take);
    case PORT_SYSTEM_B: return system_b_read(m);
    case PORT_RTC:      return pc_rtc_read(&m->rtc, port, take);
    case PORT_SYSTEM_A: return m->port92;
    case PORT_VGA:      return pc_vga_read(&m->vga, port, take);
    case PORT_DMA:      return pc_dma_read(&m->dma, port, take);
    case PORT_DMA_PAGE: return pc_dma_page_read(&m->dma, port);
    case PORT_SOUND:    return pc_sound_read(m, port, take);
    case PORT_CGA:      return pc_cga_read(&m->cga, port, take);
    case PORT_MDA:      return pc_mda_read(&m->mda, port, take);
    case PORT_GAME:     return pc_gameport_read(&m->gameport, pc_machine_now(m));
    default:            return 0xFF;
    }
}

static void port_write8(PcMachine *m, uint16_t port, uint8_t v)
{
    switch (m->port_device[port]) {
    case PORT_PIC0:     pc_pic_write(&m->pic, 0, port & 1, v); break;
    case PORT_PIC1:     pc_pic_write(&m->pic, 1, port & 1, v); break;
    case PORT_PIT:
        pc_speaker_update(&m->speaker);   /* counter 2 may change */
        pc_pit_write(&m->pit, port & 3, v);
        break;
    case PORT_KBC:      pc_kbc_write(&m->kbc, port, v); break;
    case PORT_SYSTEM_B: system_b_write(m, v); break;
    case PORT_RTC:      pc_rtc_write(&m->rtc, port, v); break;
    case PORT_SYSTEM_A: system_a_write(m, v); break;
    case PORT_VGA:      pc_vga_write(&m->vga, port, v); break;
    case PORT_DMA:      pc_dma_write(&m->dma, port, v); break;
    case PORT_DMA_PAGE: pc_dma_page_write(&m->dma, port, v); break;
    case PORT_SOUND:    pc_sound_write(m, port, v); break;
    case PORT_FPU:      pc_pic_set_irq(&m->pic, 13, false); break;   /* the error latch */
    case PORT_CGA:      pc_cga_write(&m->cga, port, v); break;
    case PORT_MDA:      pc_mda_write(&m->mda, port, v); break;
    case PORT_GAME:     pc_gameport_write(&m->gameport, pc_machine_now(m)); break;
    default:            break;   /* POST codes, absent devices */
    }
}

/* Word and dword accesses are byte accesses to consecutive ports, as on
 * the 8-bit devices of the ISA bus. */
static uint32_t cpu_port_in(void *user, uint16_t port, unsigned size)
{
    PcMachine *m = (PcMachine *)user;
    uint32_t v = 0;
    unsigned i;
    for (i = 0; i < size; i++) {
        v |= (uint32_t)port_read8(m, (uint16_t)(port + i), true) << (i * 8);
    }
    return v;
}

static void cpu_port_out(void *user, uint16_t port, uint32_t value, unsigned size)
{
    PcMachine *m = (PcMachine *)user;
    unsigned i;
    for (i = 0; i < size; i++) {
        port_write8(m, (uint16_t)(port + i), (uint8_t)(value >> (i * 8)));
    }
}

/* ---- Wiring ------------------------------------------------------------ */

static uint8_t cpu_int_ack(void *user)
{
    return pc_pic_ack(&((PcMachine *)user)->pic);
}

static X86TrapResult cpu_trap(void *user, X86Cpu *cpu, uint16_t number)
{
    PcMachine *m = (PcMachine *)user;
    unsigned i;
    CORE_UNUSED(cpu);
    for (i = 0; i < m->trap_count; i++) {
        if (number >= m->traps[i].first && number <= m->traps[i].last) {
            return m->traps[i].fn(m->traps[i].user, m, number);
        }
    }
    return X86_TRAP_STOP;   /* nobody serves it */
}

static void pic_intr(void *user, bool asserted)
{
    PcMachine *m = (PcMachine *)user;
    if (m->cpu != NULL) {
        x86_cpu_set_intr(m->cpu, asserted);
    }
}

static void irq0(void *user, bool level)
{
    pc_pic_set_irq(&((PcMachine *)user)->pic, 0, level);
}

static void irq1(void *user, bool level)
{
    pc_pic_set_irq(&((PcMachine *)user)->pic, 1, level);
}

static void sb_irq(void *user, unsigned irq, bool level)
{
    pc_pic_set_irq(&((PcMachine *)user)->pic, irq & 15, level);
}

static void irq8(void *user, bool level)
{
    pc_pic_set_irq(&((PcMachine *)user)->pic, 8, level);
}

/* The 387's FERR latches IRQ 13 until port F0h is written (the AT's way). */
static void cpu_ferr(void *user, bool asserted)
{
    if (asserted) {
        pc_pic_set_irq(&((PcMachine *)user)->pic, 13, true);
    }
}

static void irq12(void *user, bool level)
{
    pc_pic_set_irq(&((PcMachine *)user)->pic, 12, level);
}

static void kbc_a20(void *user, bool enabled)
{
    CORE_UNUSED(enabled);
    update_a20((PcMachine *)user);
}

static void kbc_reset(void *user)
{
    pc_machine_reset_cpu((PcMachine *)user);
}

/* The adapter's window: the VGA's memory logic for every access (planes,
 * latches, write modes), or the CGA's or the MDA's memory. */
static uint8_t video_read(void *user, uint32_t address)
{
    PcMachine *m = (PcMachine *)user;
    switch (pc_video_card(m->video)) {
    case PC_VIDEO_CARD_CGA:
        return address >= PC_CGA_FIRST && address <= PC_CGA_LAST
                   ? pc_cga_mem_read(&m->cga, address) : 0xFF;
    case PC_VIDEO_CARD_MDA:
        return address >= PC_MDA_FIRST && address <= PC_MDA_LAST
                   ? pc_mda_mem_read(&m->mda, address) : 0xFF;
    default:
        return address >= PC_VGA_FIRST && address <= PC_VGA_LAST
                   ? pc_vga_mem_read(&m->vga, address, true) : 0xFF;
    }
}

/* A look without effects: no latches, no snow. */
static uint8_t video_peek(void *user, uint32_t address)
{
    PcMachine *m = (PcMachine *)user;
    if (pc_video_card(m->video) != PC_VIDEO_CARD_VGA) {
        return pc_video_peek(m, address);
    }
    return address >= PC_VGA_FIRST && address <= PC_VGA_LAST
               ? pc_vga_mem_read(&m->vga, address, false) : 0xFF;
}

static void video_write(void *user, uint32_t address, uint8_t value)
{
    PcMachine *m = (PcMachine *)user;
    switch (pc_video_card(m->video)) {
    case PC_VIDEO_CARD_CGA:
        if (address >= PC_CGA_FIRST && address <= PC_CGA_LAST) {
            pc_cga_mem_write(&m->cga, address, value);
        }
        break;
    case PC_VIDEO_CARD_MDA:
        if (address >= PC_MDA_FIRST && address <= PC_MDA_LAST) {
            pc_mda_mem_write(&m->mda, address, value);
        }
        break;
    default:
        if (address >= PC_VGA_FIRST && address <= PC_VGA_LAST) {
            pc_vga_mem_write(&m->vga, address, value);
        }
        break;
    }
}

uint32_t pc_machine_lfb_address(const PcMachine *m)
{
    uint32_t above = m->ram_size > PC_LFB_ALIGN ? m->ram_size : PC_LFB_ALIGN;
    return (above + PC_LFB_ALIGN - 1) & ~(PC_LFB_ALIGN - 1);
}

/* The SVGA's linear frame buffer: its pages straight to its memory, where
 * the memory map reaches and RAM is not. */
static void lfb_changed(void *user)
{
    PcMachine *m = (PcMachine *)user;
    uint32_t end = pc_machine_lfb_address(m) + PC_S3_VRAM_SIZE;
    if (m->lfb_size != 0) {
        x86_memmap_unmap(&m->memory, m->lfb_base, m->lfb_size);
        m->lfb_size = 0;
    }
    if (m->vga.lfb_on && m->vga.lfb_base >= m->ram_size && m->vga.lfb_base >= ONE_MB &&
        m->vga.lfb_base + m->vga.lfb_size <= end && m->vga.lfb_size >= X86_PAGE_SIZE) {
        m->lfb_base = m->vga.lfb_base;
        m->lfb_size = m->vga.lfb_size;
        x86_memmap_map(&m->memory, m->lfb_base, m->lfb_size, m->vga.vram, true);
    }
}

static EmuTime sched_now(void *user)
{
    PcMachine *m = (PcMachine *)user;
    return m->cpu != NULL ? x86_cpu_cycles(m->cpu) : 0;
}

static void sched_sooner(void *user, EmuTime when)
{
    PcMachine *m = (PcMachine *)user;
    if (m->cpu != NULL) {
        x86_cpu_limit_run(m->cpu, when);
    }
}

/* ---- Object ------------------------------------------------------------ */

PcMachine *pc_machine_create(const PcConfig *config)
{
    PcMachine *m = CORE_NEW(PcMachine);
    X86Host host;
    PcKbcHost kbc_host;
    uint32_t map_size;
    CORE_ASSERT(config->cpu_hz != 0 && config->ram_kb >= PC_CONVENTIONAL_KB);
    m->config = *config;
    m->video = config->video;
    m->sound_card = config->sound_card;
    build_port_map(m);
    /* One block indexed by physical address; the 384 KB under 1 MB are
     * not RAM (as on most ATs) and stay unused. */
    m->ram_size = config->ram_kb > 1024u ? config->ram_kb * 1024u : PC_CONVENTIONAL_KB * 1024u;
    m->ram = (uint8_t *)core_alloc_zero(m->ram_size > ONE_MB ? m->ram_size : ONE_MB);
    m->rom = (uint8_t *)core_alloc_zero(PC_ROM_SIZE);
    map_size = pc_machine_lfb_address(m) + PC_S3_VRAM_SIZE;   /* RAM, and the LFB */
    x86_memmap_init(&m->memory, map_size);
    x86_memmap_map(&m->memory, 0, PC_CONVENTIONAL_KB * 1024u, m->ram, true);
    if (m->ram_size > ONE_MB) {
        x86_memmap_map(&m->memory, ONE_MB, m->ram_size - ONE_MB, m->ram + ONE_MB, true);
    }
    x86_memmap_map(&m->memory, PC_ROM_BASE, PC_ROM_SIZE, m->rom, false);

    emu_sched_init(&m->sched, sched_now, sched_sooner, m);
    pc_pic_init(&m->pic, pic_intr, m);
    pc_pit_init(&m->pit, &m->sched, config->cpu_hz, irq0, m);
    kbc_host.user = m;
    kbc_host.irq1 = irq1;
    kbc_host.irq12 = irq12;
    kbc_host.a20 = kbc_a20;
    kbc_host.reset = kbc_reset;
    pc_kbc_init(&m->kbc, &m->sched, config->cpu_hz, &kbc_host);
    pc_rtc_init(&m->rtc, &m->sched, config->cpu_hz, config->rtc_start, irq8, m);
    pc_vga_init(&m->vga, &m->sched, config->cpu_hz);
    pc_vga_set_lfb_listener(&m->vga, lfb_changed, m);
    pc_cga_init(&m->cga, &m->sched, config->cpu_hz);
    pc_cga_set_monitor(&m->cga, config->monitor);
    pc_mda_init(&m->mda, &m->sched, config->cpu_hz);
    emu_sound_init(&m->sound, &m->sched, config->cpu_hz);
    pc_speaker_init(&m->speaker, &m->pit, &m->sound);
    pc_gameport_init(&m->gameport, config->cpu_hz);
    pc_opl_init(&m->opl, &m->sound, &m->sched, config->cpu_hz);
    pc_opl_init(&m->opl_right, &m->sound, &m->sched, config->cpu_hz);
    pc_dma_init(&m->dma, &m->memory);
    pc_sb_init(&m->sb, &m->sound, &m->sched, &m->dma, config->cpu_hz, sb_irq, m);
    m->memory.handlers.user = m;
    m->memory.handlers.read8 = video_read;
    m->memory.handlers.peek8 = video_peek;
    m->memory.handlers.write8 = video_write;

    memset(&host, 0, sizeof(host));
    host.user = m;
    host.port_in = cpu_port_in;
    host.port_out = cpu_port_out;
    host.int_ack = cpu_int_ack;
    host.trap = cpu_trap;
    host.ferr = cpu_ferr;
    m->cpu = x86_cpu_create(&m->memory, &host);
    x86_cpu_set_model(m->cpu, config->cpu);
    x86_cpu_set_fpu(m->cpu, !config->without_fpu);
    x86_cpu_set_trap_range(m->cpu, PC_ROM_BASE, PC_ROM_BASE + PC_ROM_SIZE - 1);
    pc_machine_power_on(m);
    return m;
}

void pc_machine_destroy(PcMachine *m)
{
    if (m == NULL) {
        return;
    }
    x86_cpu_destroy(m->cpu);
    pc_vga_fini(&m->vga);
    pc_cga_fini(&m->cga);
    pc_mda_fini(&m->mda);
    emu_sound_fini(&m->sound);
    x86_memmap_fini(&m->memory);
    core_free(m->rom);
    core_free(m->ram);
    core_free(m);
}

static void cpu_to_reset_vector(PcMachine *m)
{
    x86_cpu_reset(m->cpu);
    x86_cpu_load_segment(m->cpu, X86_CS, 0xF000);   /* base F0000h: no ROM at the top of 4 GB */
    end_monitor(m);
    update_a20(m);
    m->reset_pending = false;
}

void pc_machine_power_on(PcMachine *m)
{
    unsigned base_kb = PC_CONVENTIONAL_KB;
    unsigned ext_kb = m->ram_size > ONE_MB ? (m->ram_size - ONE_MB) / 1024u : 0;
    memset(m->ram, 0, m->ram_size > ONE_MB ? m->ram_size : ONE_MB);
    x86_memmap_touch(&m->memory, 0, m->ram_size);
    x86_cpu_set_model(m->cpu, m->config.cpu);   /* the CPU chosen for this power-on */
    x86_cpu_reset(m->cpu);
    pc_pic_reset(&m->pic);
    pc_speaker_reset(&m->speaker);   /* before the PIT it sounds from */
    pc_gameport_reset(&m->gameport);
    pc_pit_reset(&m->pit);
    pc_kbc_reset(&m->kbc);
    pc_rtc_reset(&m->rtc, base_kb, ext_kb);
    m->video = m->config.video;
    build_port_map(m);
    pc_vga_set_model(&m->vga, VGA_MODELS[m->video]);
    pc_vga_reset(&m->vga);
    pc_cga_reset(&m->cga);
    pc_mda_reset(&m->mda, m->video == PC_VIDEO_HERCULES);
    pc_dma_reset(&m->dma);
    pc_sound_power_on(m);   /* the card's chips, each reset */
    m->port61 = 0;
    m->port92 = 0;
    end_monitor(m);
    if (m->power_on != NULL) {
        m->power_on(m->power_on_user, m);
    }
    x86_memmap_touch(&m->memory, PC_ROM_BASE, PC_ROM_SIZE);
    cpu_to_reset_vector(m);
}

void pc_machine_add_traps(PcMachine *m, uint16_t first, uint16_t last, PcTrapFn fn, void *user)
{
    PcTrapRange *r;
    CORE_ASSERT(m->trap_count < PC_MAX_TRAP_RANGES && fn != NULL && first <= last);
    r = &m->traps[m->trap_count++];
    r->first = first;
    r->last = last;
    r->fn = fn;
    r->user = user;
}

void pc_machine_remove_traps(PcMachine *m, PcTrapFn fn, void *user)
{
    unsigned i, kept = 0;
    for (i = 0; i < m->trap_count; i++) {
        if (m->traps[i].fn != fn || m->traps[i].user != user) {
            m->traps[kept++] = m->traps[i];
        }
    }
    m->trap_count = kept;
}

void pc_machine_set_power_on(PcMachine *m, void (*fn)(void *user, PcMachine *machine), void *user)
{
    m->power_on = fn;
    m->power_on_user = user;
}

void pc_machine_set_cpu(PcMachine *m, X86Model model)
{
    CORE_ASSERT(model < X86_MODEL_COUNT);
    m->config.cpu = model;
}

void pc_machine_set_sound(PcMachine *m, PcSoundCard card)
{
    CORE_ASSERT(card < PC_SOUND_CARD_COUNT);
    m->config.sound_card = card;
}

void pc_machine_set_video(PcMachine *m, PcVideoAdapter adapter)
{
    CORE_ASSERT(adapter < PC_VIDEO_ADAPTER_COUNT);
    m->config.video = adapter;
}

void pc_machine_set_video_monitor(PcMachine *m, PcVideoMonitor monitor)
{
    CORE_ASSERT(monitor < PC_VIDEO_MONITOR_COUNT);
    m->config.monitor = monitor;
    pc_cga_set_monitor(&m->cga, monitor);
}

void pc_machine_reset_cpu(PcMachine *m)
{
    m->reset_pending = true;
    x86_cpu_limit_run(m->cpu, x86_cpu_cycles(m->cpu));
}

uint8_t pc_machine_peek(PcMachine *m, uint16_t port)
{
    return port_read8(m, port, false);
}

uint8_t pc_machine_in(PcMachine *m, uint16_t port)
{
    return port_read8(m, port, true);
}

void pc_machine_out(PcMachine *m, uint16_t port, uint8_t value)
{
    port_write8(m, port, value);
}

void pc_machine_set_irq(PcMachine *m, unsigned irq, bool level)
{
    pc_pic_set_irq(&m->pic, irq, level);
}

/* ---- Run loop ---------------------------------------------------------- */

static PcStop run(PcMachine *m, uint64_t cycles)
{
    EmuTime now = x86_cpu_cycles(m->cpu);
    EmuTime end = now + cycles;
    while (now < end) {
        EmuTime deadline = emu_sched_next(&m->sched);
        X86StopReason stop = X86_STOP_NONE;
        if (deadline > end) {
            deadline = end;
        }
        if (deadline > now) {
            stop = x86_cpu_run(m->cpu, (int64_t)(deadline - now));
            now = x86_cpu_cycles(m->cpu);
        }
        emu_sched_run_due(&m->sched, now);
        if (m->reset_pending || stop == X86_STOP_SHUTDOWN) {
            cpu_to_reset_vector(m);   /* the AT resets the CPU on a shutdown cycle */
            continue;
        }
        switch (stop) {
        case X86_STOP_HALT:        return PC_STOP_HALT;
        case X86_STOP_TRAP:        return PC_STOP_TRAP;
        case X86_STOP_UNSUPPORTED: return PC_STOP_UNSUPPORTED;
        case X86_STOP_BREAK:       return PC_STOP_BREAK;
        case X86_STOP_WATCH:       return PC_STOP_WATCH;
        default:                   break;
        }
    }
    return PC_STOP_NONE;
}

PcStop pc_machine_run(PcMachine *m, uint64_t cycles)
{
    PcStop stop = run(m, cycles);
    emu_sound_flush(&m->sound);
    return stop;
}
