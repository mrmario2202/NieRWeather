#include <stdio.h>
int vt_count(void); const char *vt_name(int i); int vt_index(int i);
int main(void) { for (int i = 0; i < vt_count(); ++i) printf("%-48s %d\n", vt_name(i), vt_index(i)); return 0; }
