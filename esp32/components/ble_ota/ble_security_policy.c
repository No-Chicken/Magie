#include "ble_security_policy.h"
bool ble_security_allowed(bool e,bool a,bool b,bool o,unsigned k)
{ return e && a && b && o && k==16; }

bool ble_management_allowed(bool active,unsigned op)
{ return !active || op==0x10 || op==0x11 || op==0x12 || op==0x17 || op==0x18 || op==0x19 || op==0x1a || op==0x1b || op==0x1e || op==0x1f; }
