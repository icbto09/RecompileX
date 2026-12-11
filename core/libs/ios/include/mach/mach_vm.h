#pragma once

#include <mach/mach_types.h>
#include <mach/message.h>
#include <mach/vm_region.h>

#ifdef __cplusplus
extern "C" {
#endif

kern_return_t mach_vm_allocate(vm_map_t target, mach_vm_address_t* address, mach_vm_size_t size, int flags);
kern_return_t mach_vm_deallocate(vm_map_t target, mach_vm_address_t address, mach_vm_size_t size);
kern_return_t mach_vm_protect(vm_map_t target, mach_vm_address_t address, mach_vm_size_t size, boolean_t setMaximum, vm_prot_t protection);
kern_return_t mach_vm_read_overwrite(vm_map_t target, mach_vm_address_t address, mach_vm_size_t size, mach_vm_address_t data, mach_vm_size_t* outSize);
kern_return_t mach_vm_write(vm_map_t target, mach_vm_address_t address, vm_offset_t data, mach_msg_type_number_t dataCount);
kern_return_t mach_vm_region(vm_map_t target, mach_vm_address_t* address, mach_vm_size_t* size, vm_region_flavor_t flavor, vm_region_info_t info, mach_msg_type_number_t* infoCount, mach_port_t* objectName);
kern_return_t mach_vm_region_recurse(vm_map_t target, mach_vm_address_t* address, mach_vm_size_t* size, natural_t* nestingDepth, vm_region_recurse_info_t info, mach_msg_type_number_t* infoCount);
kern_return_t mach_vm_map(vm_map_t target, mach_vm_address_t* address, mach_vm_size_t size, mach_vm_offset_t mask, int flags, mem_entry_name_port_t object, memory_object_offset_t offset, boolean_t copy, vm_prot_t currentProtection, vm_prot_t maximumProtection, vm_inherit_t inheritance);
kern_return_t mach_vm_remap(vm_map_t target, mach_vm_address_t* targetAddress, mach_vm_size_t size, mach_vm_offset_t mask, int flags, vm_map_t sourceTask, mach_vm_address_t sourceAddress, boolean_t copy, vm_prot_t* currentProtection, vm_prot_t* maximumProtection, vm_inherit_t inheritance);

#ifdef __cplusplus
}
#endif
