// No pointer in World at War's menus: a controller moves them (menu_pointer.h).
#include <ppc_recomp_shared.h>
#include "menu_pointer.h"

bool menu_pointer::There() { return false; }
menu_pointer::Under menu_pointer::At(PPCContext&, uint8_t*, float, float) { return Under::NoChoice; }
bool menu_pointer::OverWorld(uint8_t*) { return false; }
