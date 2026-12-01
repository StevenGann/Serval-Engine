// serval_add_rom()'s VM_IWRAM: a ROM that links this object runs its scripts'
// common ops from IWRAM (src/core/vm_internal.h, docs/vm.md "Where the
// interpreter runs"). Defining serval_vm_execute is all it takes: the VM's
// reference to it is weak, and this one keeps the interpreter with the fast
// ops, and the fast ops, in the link.

#include "../core/vm_internal.h"

ServalVmExecute* const serval_vm_execute = serval_vm_execute_fast;
