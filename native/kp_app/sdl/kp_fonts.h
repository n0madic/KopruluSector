/*
 * The vector fonts inside the program (ADR 0029): SIL Open Font License files of third_party/fonts, turned into C arrays at
 * build time (tools/embed_fonts.cmake), the last place read_vector_fonts looks, so that a release build needs no data/
 * folder beside it.
 */
#ifndef KP_FONTS_H
#define KP_FONTS_H

#include <stddef.h>

typedef struct {
	const char *name; /* the file's path under third_party/fonts (KP_DATA_VECTOR_FONT_FILES' second member) */
	const unsigned char *data;
	size_t size;
} KpEmbeddedFont;

/* Ends with an entry whose name is NULL. */
extern const KpEmbeddedFont KP_EMBEDDED_FONTS[];

#endif
