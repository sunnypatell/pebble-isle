// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_STRIP_H
#define PI_STRIP_H

#include <gctypes.h>

// gx transforms every index it is sent and keeps none for the next triangle, so a mesh in strips
// costs the gpu less than half of the same mesh as loose triangles

// joins triangles that share an edge. out receives the vertices (room for ntri * 3), len the vertex
// count of each strip (room for ntri); a strip of 3 is a triangle nothing could join. returns the strips
int strip_make(const u16* tri, int ntri, int nverts, u16* out, u16* len);

// a ready display list with nattr 16-bit indices per vertex, all the same. triangles come in
// counter-clockwise seen from the front, the way the mesh builder winds them
void* strip_dl(const u16* tri, int ntri, int nverts, int nattr, u8 fmt, u32* size);

#endif
