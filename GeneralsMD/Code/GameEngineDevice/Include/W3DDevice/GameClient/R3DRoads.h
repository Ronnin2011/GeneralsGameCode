/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the roads' own shader - the road textures, and their relief maps lit by the sun.
*/

// Ronin @feature 12/12/2026 DX9: roads on a shader (docs/Terrain_HD_Work.md 2q). W3DRoadBuffer::drawRoads calls begin, a draw
// per road type, end (Road_vs/_ps: what the 2003 passes drew, plus <texture>_NRM lit as the terrain's bumps).
#pragma once

#include "Lib/BaseType.h"

class DX8VertexBufferClass;
class DX8IndexBufferClass;
class TextureClass;
class W3DRoadBuffer;
class Vector2;

class R3DRoads
{
public:
	// TRUE when the shader draws the roads this frame (loaded, switched on); FALSE = the 2003 passes draw them.
	static Bool begin(TextureClass *clouds, TextureClass *lightMap);
	// One road type, after its RoadType::applyTexture: its texture names its relief map (<name>_NRM, Art/Textures).
	static void draw(TextureClass *roadTexture, DX8VertexBufferClass *vb, DX8IndexBufferClass *ib, Int numVertices, Int numIndices);
	static void end(void);			// the device's states back; the wrapper re-applies its own
	static void shutdown(void);		// frees the shaders and the relief maps while the device exists

	static void setEnabled(Bool on);	// the panel's `roads on|off`: off = the 2003 passes (not saved)
	static Bool isEnabled(void);
	static Bool isLoaded(void);			// both shaders created
	static Int reliefCount(void);		// road textures looked up so far, and
	static const char *reliefName(Int i, Bool *found, Int *verts, Int *indices);	// each one's name, relief map, last draw's size

	// Ronin @feature 12/12/2026 DX9: smooth bends - every bend a circular arc of 5-degree pieces, the texture running on along
	// the road (W3DRoadBuffer::insertArcAt); off = 2003's 30-degree curve tiles and sharp small bends. Read when roads load.
	static Bool smoothBends(void);
	static void setSmoothBends(Bool on);
	// Ronin @feature 12/12/2026 DX9: a smooth bend's column heights (W3DRoadBuffer::loadArc): its ends the straights' end columns,
	// the rest the terrain's surface, lifted as the straights float at each end, small rises ironed as 2003's straights.
	static void arcHeights(const Vector2 *top, const Vector2 *bottom, Int pieces, Real halfWidth, Real *z);
	static void setRoadBuffer(W3DRoadBuffer *roads);	// the map's roads, as they load (the panel's live rebuild)
	static void forgetRoadBuffer(W3DRoadBuffer *roads);
	static Bool reloadRoads(void);		// lays the map's roads again; FALSE = none loaded

	// Ronin @feature 12/12/2026 DX9: what each joint of the map's roads became (noted as roads load), for `roads joints`.
	enum JointKind { JOINT_ARC, JOINT_STRAIGHT_ON, JOINT_MITRE_SHORT, JOINT_MITRE_ANGLED, JOINT_MITRE_HAIRPIN, JOINT_MITRE_NO_ROOM,
		JOINT_MITRE_FULL, JOINT_TEXTURE_START, JOINT_FADE_CAP, JOINT_TILE_Y, JOINT_TILE_SWITCH, JOINT_TILE_TEE, JOINT_TILE_CROSS,
		JOINT_KINDS };
	static void clearJoints(void);
	static void noteJoint(Real x, Real y, Int kind, Real turnDeg, Real radius, Int roadID);
	static Int jointCount(void);
	static Bool getJoint(Int i, Real *x, Real *y, Int *kind, Real *turnDeg, Real *radius, Int *roadID);
	static const char *jointKindName(Int kind);
};
