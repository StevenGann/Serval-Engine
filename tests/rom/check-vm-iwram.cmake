# Checks from a ROM's link map whether the VM's fast ops are linked:
#
#   cmake -DMAP=<rom>.map -DFAST_OPS=on|off -P check-vm-iwram.cmake
#
# off: a ROM made without serval_add_rom()'s VM_IWRAM, which must keep its
# IWRAM (docs/vm.md "Where the interpreter runs"): the map's memory layout
# has no serval_vm_execute_fast (the interpreter that uses them) and no
# vm_iwram.c.obj. on: a ROM made with it has both.
file(READ "${MAP}" map)
string(FIND "${map}" "Linker script and memory map" start)
if(start EQUAL -1)
    message(FATAL_ERROR "${MAP}: no memory map in it")
endif()
string(SUBSTRING "${map}" ${start} -1 linked)
string(FIND "${linked}" "serval_vm_execute_fast" function)
string(FIND "${linked}" "vm_iwram.c.obj" object)
if(FAST_OPS STREQUAL "off")
    if(NOT function EQUAL -1 OR NOT object EQUAL -1)
        message(FATAL_ERROR "${MAP}: links the VM's fast ops without VM_IWRAM")
    endif()
elseif(FAST_OPS STREQUAL "on")
    if(function EQUAL -1 OR object EQUAL -1)
        message(FATAL_ERROR "${MAP}: VM_IWRAM, but the VM's fast ops are not linked")
    endif()
else()
    message(FATAL_ERROR "FAST_OPS must be on or off")
endif()
message(STATUS "${MAP}: the VM's fast ops ${FAST_OPS}: ok")
