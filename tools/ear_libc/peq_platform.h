/* What patch/peq.h's players get from the build's generated header of this name, for q2ear (ear.c, mp3_msa.c): a program of
 * its own, linked to the Q2's libc and libmad by their plain names. */
long time(long *);
void *memalign(unsigned, unsigned), *calloc(unsigned, unsigned), *memset(void *, int, unsigned), *memcpy(void *, const void *, unsigned);
void free(void *);
int memcmp(const void *, const void *, unsigned), strcmp(const char *, const char *), strncmp(const char *, const char *, unsigned);
unsigned strlen(const char *);
int read(int, void *, unsigned), write(int, const void *, unsigned);
void mad_synth_frame(void *, const void *);
