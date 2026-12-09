#ifndef RIO_CTYPE_H
#define RIO_CTYPE_H
#ifdef __cplusplus
extern "C" {
#endif
int toupper(int c);
int tolower(int c);
int isalpha(int c);
int isdigit(int c);
int isalnum(int c);
int isspace(int c);
int isupper(int c);
int islower(int c);
int isprint(int c);
int isxdigit(int c);
int ispunct(int c);
#ifdef __cplusplus
}
#endif
#endif
