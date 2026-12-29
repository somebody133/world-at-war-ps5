// What the recompiler's libraries call and no console module has.
int ffs(int value) { return value ? __builtin_ctz((unsigned)value) + 1 : 0; }
