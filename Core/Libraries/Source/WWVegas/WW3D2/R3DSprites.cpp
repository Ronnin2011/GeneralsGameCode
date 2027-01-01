/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2027 The Generals Online Team
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// FILE: R3DSprites.cpp
// Author: Ronin, January 2027
// Desc: The particles that face the camera, on their way to the sorting pool, and the order the pool draws in.

#include "R3DSprites.h"

#include "dx8fvf.h"
#include "pointgr.h"
#include "Renderer.h"
#include "sortingrenderer.h"
#include "texture.h"
#include "vertmaterial.h"
#include "ww3d.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <vector>

namespace
{
	struct Group	// one texture and blend: one entry of the pool a frame
	{
		RefCountPtr<TextureClass>	texture;
		ShaderClass					shader;
		std::vector<R3DSprite>		sprites;	// its size is the room, `used` the count
		unsigned					used = 0;
		unsigned					submitted = 0;
	};
	struct Cell { float left, top, right, bottom; };

	std::vector<Group> s_groups;	// the first s_groupCount are this frame's; the others keep their memory
	unsigned s_groupCount = 0;
	unsigned s_open = 0;
	std::vector<Cell> s_cells;

	enum { SPRITES_A_NODE = 16383 };	// four corners each, counted in 16 bits
}

bool R3DSprites::sorts(const ShaderClass &shader)
{
	return shader.Get_Dst_Blend_Func() != ShaderClass::DSTBLEND_ZERO && shader.Get_Alpha_Test() == ShaderClass::ALPHATEST_DISABLE &&
		WW3D::Is_Sorting_Enabled();
}

R3DSprite *R3DSprites::open(TextureClass *texture, const ShaderClass &shader, const RectClass &cell, unsigned room, unsigned &place)
{
	s_open = 0;
	while (s_open < s_groupCount && (s_groups[s_open].texture.Peek() != texture || s_groups[s_open].shader.Get_Bits() != shader.Get_Bits()))
		++s_open;
	if (s_open == s_groupCount)
	{
		if (s_groupCount == s_groups.size())
			s_groups.emplace_back();
		Group &fresh = s_groups[s_groupCount++];
		fresh.texture = RefCountPtr<TextureClass>::Create_Add_Ref(texture);
		fresh.shader = shader;
		fresh.used = fresh.submitted = 0;
	}

	Group &group = s_groups[s_open];
	if (group.sprites.size() < group.used + room)
		group.sprites.resize(std::max<size_t>(group.used + room, group.sprites.size() * 2));

	const Cell c = { cell.Left, cell.Top, cell.Left + cell.Width(), cell.Top + cell.Height() };
	if (s_cells.empty() || memcmp(&s_cells.back(), &c, sizeof(c)) != 0)
		s_cells.push_back(c);
	place = (unsigned)(s_cells.size() - 1) << 8;
	return group.sprites.data() + group.used;
}

void R3DSprites::close(unsigned count)
{
	s_groups[s_open].used += count;
}

void R3DSprites::submit()
{
	for (unsigned i = 0; i < s_groupCount; ++i)
	{
		Group &group = s_groups[i];
		if (group.submitted == group.used)
			continue;

		// As PointGroupClass::Render sets it: in view space already, lit by nothing, its colour on the texture, seen from both sides.
		ShaderClass shader = group.shader;
		shader.Set_Cull_Mode(ShaderClass::CULL_MODE_DISABLE);
		shader.Set_Primary_Gradient(ShaderClass::GRADIENT_MODULATE);
		shader.Set_Texturing(group.texture.Peek() != nullptr ? ShaderClass::TEXTURING_ENABLE : ShaderClass::TEXTURING_DISABLE);

		Matrix4x4 view;
		const Matrix4x4 identity(true);
		Renderer::Get_Transform(RenderTransform_View, view);
		Renderer::Set_Transform(RenderTransform_World, identity);
		Renderer::Set_Transform(RenderTransform_View, identity);
		VertexMaterialClass *material = VertexMaterialClass::Get_Preset(VertexMaterialClass::PRELIT_DIFFUSE);
		Renderer::Set_Material(material);
		REF_PTR_RELEASE(material);
		Renderer::Set_Shader(shader);
		Renderer::Set_Texture(0, group.texture.Peek());

		while (group.submitted < group.used)
		{
			const unsigned count = std::min<unsigned>(group.used - group.submitted, SPRITES_A_NODE);
			SortingRendererClass::Insert_Sprites(i, group.submitted, count);
			group.submitted += count;
		}
		Renderer::Set_Transform(RenderTransform_View, view);
	}
}

void R3DSprites::clear()
{
	for (unsigned i = 0; i < s_groupCount; ++i)
		s_groups[i].texture.Clear();
	s_groupCount = 0;
	s_cells.clear();
}

namespace
{
	// What the pool sorts: a triangle, a sprite with both of its triangles, or a whole mesh.
	struct Entry
	{
		unsigned	key;	// its depth, as a number that sorts the same way
		unsigned	item;	// its node << 16 | its number in the node
	};
	enum Kind : unsigned char { TRIANGLES, SPRITES, WHOLE };
	struct PoolNode
	{
		const TempIndexStruct	*triangles;
		unsigned				count;
		unsigned				vertex;	// sprites: the first corner
		Kind					kind;
	};

	std::vector<Entry> s_entries, s_spare;
	std::vector<PoolNode> s_nodes;
	std::vector<ShortVectorIStruct> s_order;
	std::vector<R3DPoolOrder::Run> s_runs;
	unsigned s_entryCount = 0;

	unsigned depthKey(float z)
	{
		const unsigned bits = (z > -1.0e30f && z < 1.0e30f) ? std::bit_cast<unsigned>(z) : 0;	// no number or infinite: as depth 0
		return (bits & 0x80000000u) ? ~bits : (bits | 0x80000000u);
	}

	void sortEntries(Entry *entries, unsigned count)
	{
		if (count <= 32)
		{
			for (unsigned i = 1; i < count; ++i)
			{
				const Entry moving = entries[i];
				unsigned at = i;
				for (; at > 0 && entries[at - 1].key > moving.key; --at)
					entries[at] = entries[at - 1];
				entries[at] = moving;
			}
			return;
		}

		// A radix sort: three passes of 11 bits, each keeping the order of the one before.
		enum { BITS = 11, BUCKETS = 1 << BITS, PASSES = 3 };
		static unsigned starts[PASSES][BUCKETS];
		memset(starts, 0, sizeof(starts));
		for (unsigned i = 0; i < count; ++i)
		{
			const unsigned key = entries[i].key;
			++starts[0][key & (BUCKETS - 1)];
			++starts[1][(key >> BITS) & (BUCKETS - 1)];
			++starts[2][key >> (2 * BITS)];
		}

		Entry *from = entries, *to = s_spare.data();
		for (int pass = 0; pass < PASSES; ++pass)
		{
			unsigned *const start = starts[pass];
			const int shift = pass * BITS;
			if (start[(from[0].key >> shift) & (BUCKETS - 1)] == count)
				continue;	// all the same here
			unsigned sum = 0;
			for (int b = 0; b < BUCKETS; ++b)
			{
				const unsigned here = start[b];
				start[b] = sum;
				sum += here;
			}
			for (unsigned i = 0; i < count; ++i)
				to[start[(from[i].key >> shift) & (BUCKETS - 1)]++] = from[i];
			std::swap(from, to);
		}
		if (from != entries)
			memcpy(entries, from, count * sizeof(Entry));
	}
}

void R3DPoolOrder::begin(unsigned triangles)
{
	if (s_entries.size() < triangles)
	{
		s_entries.resize(triangles);
		s_spare.resize(triangles);
		s_order.resize(triangles);
	}
	s_entryCount = 0;
	s_nodes.clear();
	s_runs.clear();
}

void R3DPoolOrder::addTriangles(unsigned node, const TempIndexStruct *triangles, unsigned count, bool whole)
{
	WWASSERT(node == s_nodes.size());
	float mean = 0.0f;
	for (unsigned i = 0; whole && i < count; ++i)
		mean += triangles[i].z;
	mean /= (float)std::max(count, 1u);
	whole = whole && count > 0 && mean > -1.0e30f && mean < 1.0e30f;
	s_nodes.push_back({ triangles, count, 0, whole ? WHOLE : TRIANGLES });

	if (whole)
	{
		s_entries[s_entryCount++] = { depthKey(mean), node << 16 };
		return;
	}
	for (unsigned i = 0; i < count; ++i)
		s_entries[s_entryCount++] = { depthKey(triangles[i].z), (node << 16) | i };
}

void R3DPoolOrder::addSprites(unsigned node, unsigned group, unsigned first, unsigned count, VertexFormatXYZNDUV2 *corners, unsigned vertex)
{
	WWASSERT(node == s_nodes.size());
	s_nodes.push_back({ nullptr, count, vertex, SPRITES });
	const R3DSprite *sprite = s_groups[group].sprites.data() + first;
	for (unsigned i = 0; i < count; ++i, ++sprite, corners += 4)
	{
		// The buffer is write-combined: whole vertices, front to back, never read.
		const Vector3 *const turned = PointGroupClass::Get_Quad_Corners((unsigned char)sprite->place);
		const Cell &cell = s_cells[sprite->place >> 8];
		const float u[4] = { cell.left, cell.left, cell.right, cell.right }, v[4] = { cell.top, cell.bottom, cell.bottom, cell.top };
		for (int k = 0; k < 4; ++k)
		{
			const VertexFormatXYZNDUV2 corner = { sprite->x + turned[k].X * sprite->size, sprite->y + turned[k].Y * sprite->size, sprite->z,
				0.0f, 0.0f, 0.0f, sprite->colour, u[k], v[k], 0.0f, 0.0f };
			corners[k] = corner;
		}
		s_entries[s_entryCount++] = { depthKey(sprite->z), (node << 16) | i };
	}
}

void R3DPoolOrder::sort()
{
	sortEntries(s_entries.data(), s_entryCount);
}

void R3DPoolOrder::regroup(const bool *additive)
{
	Entry *const entries = s_entries.data();
	for (unsigned start = 0; start < s_entryCount; ++start)
	{
		if (!additive[entries[start].item >> 16])
			continue;
		unsigned end = start + 1;
		while (end < s_entryCount && additive[entries[end].item >> 16])
			++end;
		if (end - start > 1)
			std::stable_sort(entries + start, entries + end, [](const Entry &a, const Entry &b) { return (a.item >> 16) < (b.item >> 16); });
		start = end;	// not additive, or the end
	}
}

const ShortVectorIStruct *R3DPoolOrder::triangles()
{
	ShortVectorIStruct *const order = s_order.data();
	unsigned count = 0;
	s_runs.clear();
	for (unsigned e = 0; e < s_entryCount; ++e)
	{
		const unsigned id = s_entries[e].item >> 16, number = s_entries[e].item & 0xFFFF;
		const PoolNode &node = s_nodes[id];
		if (node.kind == SPRITES)
		{
			const unsigned corner = node.vertex + number * 4;
			order[count++] = { (unsigned short)corner, (unsigned short)(corner + 1), (unsigned short)(corner + 2) };
			order[count++] = { (unsigned short)(corner + 2), (unsigned short)(corner + 3), (unsigned short)corner };
		}
		else if (node.kind == WHOLE)
		{
			// Its own triangles are back to front too.
			static std::vector<Entry> own;
			own.resize(node.count);
			for (unsigned i = 0; i < node.count; ++i)
				own[i] = { depthKey(node.triangles[i].z), i };
			sortEntries(own.data(), node.count);
			for (unsigned i = 0; i < node.count; ++i)
				order[count + i] = node.triangles[own[i].item].tri;
			count += node.count;
		}
		else
		{
			order[count++] = node.triangles[number].tri;
		}

		if (s_runs.empty() || s_runs.back().node != id)
			s_runs.push_back({ id, count });
		else
			s_runs.back().end = count;
	}
	return order;
}

const R3DPoolOrder::Run *R3DPoolOrder::runs()
{
	return s_runs.data();
}
