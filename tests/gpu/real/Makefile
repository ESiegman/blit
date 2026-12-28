ARCH ?= native
HIPCC ?= $(firstword $(wildcard $(ROCM_PATH)/bin/hipcc /opt/rocm/bin/hipcc) hipcc)

waves: waves.hip
	$(HIPCC) -g -O2 --offload-arch=$(ARCH) -o $@ $<
graph: graph.hip
	$(HIPCC) -g -O2 --offload-arch=$(ARCH) -o $@ $<
unsteady: unsteady.hip
	$(HIPCC) -g -O2 --offload-arch=$(ARCH) -o $@ $<
slow: waves.hip
	$(HIPCC) -g -O0 --offload-arch=$(ARCH) -o $@ $<
hold: hold.hip
	$(HIPCC) -g -O2 --offload-arch=$(ARCH) -o $@ $<
fault: fault.hip
	$(HIPCC) -g -O2 --offload-arch=$(ARCH) -o $@ $<
full: full.hip
	$(HIPCC) -g -O2 --offload-arch=$(ARCH) -o $@ $<
past: past.hip
	$(HIPCC) -g -O2 -fsanitize=address -shared-libsan --offload-arch=$(ARCH):xnack+ -o $@ $<
