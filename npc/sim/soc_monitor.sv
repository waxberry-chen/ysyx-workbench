// Passive simulation-only binding. CPU BlackBox ABI and data path stay unchanged.

module npc_soc_cpu_monitor (
    input        clock,
    input        reset,
    input        commit_valid,
    input [31:0] pc,
    input [31:0] inst,
    input [31:0] a0,
    input [31:0] gpr [0:15],
    input [31:0] mstatus,
    input [31:0] mtvec,
    input [31:0] mepc,
    input [31:0] mcause,
    input [31:0] mie,
    input [31:0] mip,
    input        interrupt_taken,
    input        timer_irq,
    input [63:0] mtime,
    input [63:0] mtimecmp,
    input        timer_valid,
    input        timer_write,
    input [31:0] timer_addr,
    input [31:0] timer_wdata,
    input [31:0] timer_rdata,
    input [2:0]  timer_size,
    input [3:0]  timer_strb,
    input        exception,
    input [31:0] cause,
    input        mem_valid,
    input        mem_write,
    input        mmio,
    input [31:0] mem_addr
);
    // C++ reads this snapshot after eval() completes the committing edge,
    // including nonblocking GPR/CSR/architectural-PC updates.
    import "DPI-C" context function void npc_soc_state_scope();
    initial npc_soc_state_scope();

    export "DPI-C" function npc_soc_state;
    function int npc_soc_state(input int index);
        if (index >= 0 && index < 16) return int'(gpr[index]);
        case (index)
            16:      return int'(pc);
            17:      return int'(mstatus);
            18:      return int'(mtvec);
            19:      return int'(mepc);
            20:      return int'(mcause);
            21:      return int'(mie);
            22:      return int'(mip);
            default: return 0;
        endcase
    endfunction

    import "DPI-C" function void npc_soc_commit(
        input int pc, inst, a0, flags, cause, addr
    );
    import "DPI-C" function void npc_soc_timer(
        input int     reset_active,
        input longint time_value,
        input longint compare_value,
        input int     irq,
        input int     valid,
        input int     write_access,
        input int     addr,
        input int     size,
        input int     data,
        input int     strb,
        input int     response,
        input int     taken,
        input int     pc,
        input int     status,
        input int     mie
    );

    always @(posedge clock) begin
        npc_soc_timer(
            int'(reset), mtime, mtimecmp, int'(timer_irq),
            int'(timer_valid), int'(timer_write), timer_addr,
            int'(timer_size), timer_wdata, int'(timer_strb), timer_rdata,
            int'(interrupt_taken), pc, mstatus, mie
        );
        if (!reset && commit_valid) begin
            npc_soc_commit(
                pc, inst, a0,
                int'({mmio, mem_write, mem_valid, exception}),
                cause, mem_addr
            );
        end
    end
endmodule

bind ysyx_25030087 npc_soc_cpu_monitor cpu_monitor (
    .clock          (clock),
    .reset          (reset),
    .commit_valid   (subsystem.commit_valid),
    .pc             (subsystem.commit_pc),
    .inst           (subsystem.commit_inst),
    .a0             (subsystem.cpu.core.u_gpr.reg_file[10]),
    .gpr            (subsystem.cpu.core.u_gpr.reg_file),
    .mstatus        (subsystem.cpu.core.u_csr.csr_mstatus),
    .mtvec          (subsystem.cpu.core.u_csr.csr_mtvec),
    .mepc           (subsystem.cpu.core.u_csr.csr_mepc),
    .mcause         (subsystem.cpu.core.u_csr.csr_mcause),
    .mie            (subsystem.cpu.core.u_csr.csr_mie),
    .mip            (subsystem.cpu.core.u_csr.csr_mip),
    .interrupt_taken(subsystem.cpu.core.interrupt_taken),
    .timer_irq      (subsystem.timer_irq),
    .mtime          (subsystem.router.clint.mtime_q),
    .mtimecmp       (subsystem.router.clint.mtimecmp_q),
    .timer_valid    (subsystem.router.clint.req_valid),
    .timer_write    (subsystem.router.clint.req_write),
    .timer_addr     (subsystem.router.clint.req_addr),
    .timer_wdata    (subsystem.router.clint.req_wdata),
    .timer_rdata    (subsystem.router.clint.rsp_data),
    .timer_size     (subsystem.router.clint.req_size),
    .timer_strb     (subsystem.router.clint.req_wstrb),
    .exception      (subsystem.commit_exception),
    .cause          (subsystem.commit_exception_cause),
    .mem_valid      (subsystem.commit_mem_valid),
    .mem_write      (subsystem.commit_mem_write),
    .mmio           (subsystem.commit_is_mmio),
    .mem_addr       (subsystem.commit_mem_addr)
);

// Read-only access to the upstream 8 KiB SRAM array for end-of-run DiffTest comparison.
module npc_soc_sram_monitor (
    input [31:0] mem [0:2047]
);
    import "DPI-C" context function void npc_soc_sram_scope();
    initial npc_soc_sram_scope();

    export "DPI-C" function npc_soc_sram_word;
    function int npc_soc_sram_word(input int index);
        return int'(mem[index]);
    endfunction
endmodule

bind mem_2048x32 npc_soc_sram_monitor sram_monitor (.mem(Memory));
