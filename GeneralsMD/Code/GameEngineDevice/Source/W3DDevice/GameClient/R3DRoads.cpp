/*
**	Command & Conquer Generals Zero Hour(tm)
**	DX9 port: the roads' own shader - the road textures, and their relief maps lit by the sun.
*/

// Ronin @feature 12/12/2026 DX9: roads on a shader (docs/Terrain_HD_Work.md 2q). See R3DRoads.h.
#include "WW3D2/dx8todx9.h"
#include "WWLib/always.h"
#include "Lib/BaseType.h"
#include "WW3D2/dx8wrapper.h"
#include "WW3D2/dx8fvf.h"
#include "WW3D2/dx8vertexbuffer.h"
#include "WW3D2/dx8indexbuffer.h"
#include "WW3D2/texture.h"
#include "WW3D2/assetmgr.h"
#include "Common/GlobalData.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/R3DRoads.h"
#include "W3DDevice/GameClient/W3DRoadBuffer.h"	// Ronin @feature 12/12/2026 DX9: the live rebuild
#include "W3DDevice/GameClient/BaseHeightMap.h"	// Ronin @feature 12/12/2026 DX9: the ground under a bend
#include "W3DDevice/GameClient/R3DRoadArc.h"
#include "Common/MapObject.h"
#include <d3dx9.h>
#include <cstring>

static IDirect3DVertexShader9	*s_vs = NULL;
static IDirect3DPixelShader9	*s_ps = NULL;
static Bool						s_triedShaders = FALSE;
static Bool						s_open = FALSE;
static Bool						s_enabled = TRUE;
static float					s_flags[4];	// c216: clouds, light map, this draw's relief map
static Bool						s_smoothBends = TRUE;	// Ronin @feature 12/12/2026 DX9: arcs for every bend (the panel's `roads bends`)
static W3DRoadBuffer			*s_roadBuffer = NULL;	// the map's roads, for the live rebuild

// Ronin @feature 12/12/2026 DX9: the joints the roads were laid with, for the panel's `roads joints`.
enum { MAX_JOINTS = 4096 };
struct JointEntry { Real x, y, turnDeg, radius; Int kind, roadID; };
static JointEntry	s_joints[MAX_JOINTS];
static Int			s_jointCount = 0;

// The relief map of each road texture, by name (a map uses a handful of road types); NULL = it has none.
enum { RELIEF_CACHE = 64 };
struct ReliefEntry
{
	char name[64];
	TextureClass *relief;
	Int verts, indices;					// Ronin @feature 12/12/2026 DX9: the last draw's size
};
static ReliefEntry	s_reliefs[RELIEF_CACHE];
static Int			s_reliefCount = 0;

// The device states this pass changes, and what they were.
static const D3DRENDERSTATETYPE ROAD_STATES[] = {
	D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_BLENDOP, D3DRS_SEPARATEALPHABLENDENABLE,
	D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_ALPHATESTENABLE, D3DRS_FOGENABLE };
enum { ROAD_STATE_COUNT = sizeof(ROAD_STATES) / sizeof(ROAD_STATES[0]) };
static DWORD s_savedStates[ROAD_STATE_COUNT];
static const D3DSAMPLERSTATETYPE ROAD_SAMPLER_STATES[] = {
	D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER };
enum { ROAD_SAMPLER_COUNT = sizeof(ROAD_SAMPLER_STATES) / sizeof(ROAD_SAMPLER_STATES[0]) };
static DWORD s_savedSamplers[4][ROAD_SAMPLER_COUNT];	// s0 the road texture, s1 the clouds, s2 the light map, s3 the relief map

static void ensureShaders(IDirect3DDevice9 *dev)
{
	if (s_triedShaders)
		return;
	s_triedShaders = TRUE;
	DWORD *blob = W3DShaderManager::readShaderFile("shaders\\Road.vso");
	if (blob != NULL)
	{
		if (FAILED(dev->CreateVertexShader(blob, &s_vs)))
			s_vs = NULL;
		HeapFree(GetProcessHeap(), 0, blob);
	}
	blob = W3DShaderManager::readShaderFile("shaders\\Road.pso");
	if (blob != NULL)
	{
		if (FAILED(dev->CreatePixelShader(blob, &s_ps)))
			s_ps = NULL;
		HeapFree(GetProcessHeap(), 0, blob);
	}
}

// "TRTrainTrack.tga" + "_NRM" -> "TRTrainTrack_NRM.tga" (a .dds of that name first, as every texture); NULL = none.
static TextureClass *loadSidecar(const char *name, const char *suffix)
{
	char file[80];
	strcpy(file, name);
	char *dot = strrchr(file, '.');
	if (dot != NULL)
		*dot = 0;
	strcat(file, suffix);
	strcat(file, ".tga");
	WW3DAssetManager *assets = WW3DAssetManager::Get_Instance();
	TextureClass *tex = (assets != NULL) ? assets->Get_Texture(file) : NULL;
	if (tex != NULL)
	{
		tex->Init();
		if (tex->Is_Missing_Texture())
			REF_PTR_RELEASE(tex);
	}
	return tex;
}

// A road texture's maps by its name, loaded once: its relief map (_NRM).
static ReliefEntry *mapsFor(const char *name)
{
	if (name == NULL || name[0] == 0)
		return NULL;
	for (Int i = 0; i < s_reliefCount; ++i)
		if (_stricmp(s_reliefs[i].name, name) == 0)
			return &s_reliefs[i];
	if (s_reliefCount >= RELIEF_CACHE || strlen(name) >= sizeof(s_reliefs[0].name) - 8)
		return NULL;
	ReliefEntry &e = s_reliefs[s_reliefCount++];
	strcpy(e.name, name);
	e.verts = 0;
	e.indices = 0;
	e.relief = loadSidecar(name, "_NRM");
	return &e;
}

static TextureClass *reliefFor(TextureClass *road)
{
	ReliefEntry *e = (road != NULL) ? mapsFor(road->Get_Texture_Name().str()) : NULL;
	return (e != NULL) ? e->relief : NULL;
}

Bool R3DRoads::begin(TextureClass *clouds, TextureClass *lightMap)
{
	IDirect3DDevice9 *dev = DX8Wrapper::_Get_D3D_Device8();
	if (!s_enabled || dev == NULL || TheGlobalData == NULL)
		return FALSE;
	ensureShaders(dev);
	if (s_vs == NULL || s_ps == NULL)
		return FALSE;

	// The camera the terrain was just drawn with (TAA's jitter in it) is on the device once the wrapper's pending changes are.
	DX8Wrapper::Apply_Render_State_Changes();
	D3DXMATRIX world, view, proj, wvp, wvpT;
	dev->GetTransform(D3DTS_WORLD, &world);
	dev->GetTransform(D3DTS_VIEW, &view);
	dev->GetTransform(D3DTS_PROJECTION, &proj);
	wvp = world * view * proj;
	D3DXMatrixTranspose(&wvpT, &wvp);

	for (Int i = 0; i < ROAD_STATE_COUNT; ++i)
		dev->GetRenderState(ROAD_STATES[i], &s_savedStates[i]);
	for (DWORD st = 0; st < 4; ++st)
		for (Int i = 0; i < ROAD_SAMPLER_COUNT; ++i)
			dev->GetSamplerState(st, ROAD_SAMPLER_STATES[i], &s_savedSamplers[st][i]);

	dev->SetVertexShaderConstantF(240, (const float *)&wvpT, 4);

	// The sun as the terrain shader takes it (HeightMap.cpp: lightPos is the direction the light TRAVELS).
	const Coord3D &lp = TheGlobalData->m_terrainLightPos[0];
	float sun[4] = { -lp.x, -lp.y, -lp.z, 0.0f };
	const float len = sqrtf(sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2]);
	if (len > 1.0e-6f)
		for (Int k = 0; k < 3; ++k)
			sun[k] /= len;
	const RGBColor &dif = TheGlobalData->m_terrainDiffuse[0];
	const RGBColor &amb = TheGlobalData->m_terrainAmbient[0];
	const float sunCol[4] = { dif.red, dif.green, dif.blue, 0.0f };
	const float ambCol[4] = { amb.red, amb.green, amb.blue, 0.0f };
	dev->SetPixelShaderConstantF(217, sun, 1);
	dev->SetPixelShaderConstantF(218, sunCol, 1);
	dev->SetPixelShaderConstantF(219, ambCol, 1);

	// The clouds and the light map as the ground's (TerrainPerMaterialShader::set): world xy x 1 / (31.5 cells), clouds drifting.
	float cloudScale = 0.0f, cloudX = 0.0f, cloudY = 0.0f;
	W3DShaderManager::getCloudMapState(&cloudScale, &cloudX, &cloudY);
	IDirect3DBaseTexture9 *cloudTex = (clouds != NULL) ? clouds->Peek_D3D_Texture() : NULL;
	IDirect3DBaseTexture9 *lightTex = (lightMap != NULL) ? lightMap->Peek_D3D_Texture() : NULL;
	const float noise[4] = { cloudScale, cloudX, cloudY, cloudScale };
	s_flags[0] = (cloudTex != NULL) ? 1.0f : 0.0f;
	s_flags[1] = (lightTex != NULL) ? 1.0f : 0.0f;
	s_flags[2] = 0.0f;
	s_flags[3] = 0.0f;
	dev->SetPixelShaderConstantF(215, noise, 1);
	dev->SetPixelShaderConstantF(216, s_flags, 1);
	dev->SetTexture(1, cloudTex);
	dev->SetSamplerState(1, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
	dev->SetSamplerState(1, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
	dev->SetSamplerState(1, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
	dev->SetSamplerState(1, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
	dev->SetSamplerState(1, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
	dev->SetTexture(2, lightTex);
	dev->SetSamplerState(2, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
	dev->SetSamplerState(2, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
	dev->SetSamplerState(2, D3DSAMP_MINFILTER, D3DTEXF_POINT);
	dev->SetSamplerState(2, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
	dev->SetSamplerState(2, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
	dev->SetSamplerState(3, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
	dev->SetSamplerState(3, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
	dev->SetSamplerState(3, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
	dev->SetSamplerState(3, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
	dev->SetSamplerState(3, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);

	// Blended into the terrain by the texture's alpha, depth tested, never written: as the 2003 road passes.
	dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
	dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
	dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
	dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
	dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
	dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
	dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
	dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
	dev->SetRenderState(D3DRS_FOGENABLE, FALSE);	// ps_3_0 draws no fixed-function fog; the terrain's shader has none either
	s_open = TRUE;
	return TRUE;
}

void R3DRoads::draw(TextureClass *roadTexture, DX8VertexBufferClass *vb, DX8IndexBufferClass *ib, Int numVertices, Int numIndices)
{
	if (!s_open || roadTexture == NULL || vb == NULL || ib == NULL || numIndices < 3)
		return;
	if (vb->Get_DX8_Vertex_Buffer() == NULL || ib->Get_DX8_Index_Buffer() == NULL || roadTexture->Peek_D3D_Texture() == NULL)
		return;
	IDirect3DDevice9 *dev = DX8Wrapper::_Get_D3D_Device8();

	// RoadType::applyTexture bound the 2003 layout, which clears the vertex shader: bind ours after it.
	dev->SetVertexShader(s_vs);
	dev->SetPixelShader(s_ps);
	dev->SetStreamSource(0, vb->Get_DX8_Vertex_Buffer(), 0, sizeof(VertexFormatXYZDUV1));
	dev->SetIndices(ib->Get_DX8_Index_Buffer());

	dev->SetTexture(0, roadTexture->Peek_D3D_Texture());
	roadTexture->Get_Filter().Apply(0);		// the road texture's own filter and wrap, as the 2003 pass set them

	TextureClass *relief = reliefFor(roadTexture);
	for (Int i = 0; i < s_reliefCount; ++i)	// the size drawn, for the panel (the road buffer drops pieces past its limits)
		if (_stricmp(s_reliefs[i].name, roadTexture->Get_Texture_Name().str()) == 0)
		{
			s_reliefs[i].verts = numVertices;
			s_reliefs[i].indices = numIndices;
		}
	if (relief != NULL && !relief->Is_Initialized())
		relief->Init();		// a device reset invalidates the asset manager's textures; Init loads it again
	IDirect3DBaseTexture9 *reliefTex = (relief != NULL) ? relief->Peek_D3D_Texture() : NULL;
	dev->SetTexture(3, reliefTex);
	s_flags[2] = (reliefTex != NULL) ? 1.0f : 0.0f;
	dev->SetPixelShaderConstantF(216, s_flags, 1);

	dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, numVertices, 0, numIndices / 3);

}

void R3DRoads::end(void)
{
	if (!s_open)
		return;
	s_open = FALSE;
	IDirect3DDevice9 *dev = DX8Wrapper::_Get_D3D_Device8();
	for (DWORD st = 0; st < 4; ++st)
		dev->SetTexture(st, NULL);
	dev->SetVertexShader(NULL);
	dev->SetPixelShader(NULL);
	for (Int i = 0; i < ROAD_STATE_COUNT; ++i)
		dev->SetRenderState(ROAD_STATES[i], s_savedStates[i]);
	for (DWORD st = 0; st < 4; ++st)
		for (Int i = 0; i < ROAD_SAMPLER_COUNT; ++i)
			dev->SetSamplerState(st, ROAD_SAMPLER_STATES[i], s_savedSamplers[st][i]);
	// The wrapper's caches no longer match the device, as after the 2003 road pixel shader (its reset invalidated them too).
	DX8Wrapper::Invalidate_Cached_Render_States();
}

void R3DRoads::shutdown(void)
{
	for (Int i = 0; i < s_reliefCount; ++i)
	{
		REF_PTR_RELEASE(s_reliefs[i].relief);
	}
	s_reliefCount = 0;
	if (s_vs != NULL)
	{
		s_vs->Release();
		s_vs = NULL;
	}
	if (s_ps != NULL)
	{
		s_ps->Release();
		s_ps = NULL;
	}
	s_triedShaders = FALSE;
}

void R3DRoads::setEnabled(Bool on) { s_enabled = on; }
Bool R3DRoads::isEnabled(void) { return s_enabled; }
Bool R3DRoads::isLoaded(void) { return (s_vs != NULL && s_ps != NULL) ? TRUE : FALSE; }
Int R3DRoads::reliefCount(void) { return s_reliefCount; }

Bool R3DRoads::smoothBends(void) { return s_smoothBends; }
void R3DRoads::setSmoothBends(Bool on) { s_smoothBends = on; }

// Ronin @feature 12/12/2026 DX9: the highest ground along bottom-top - its cells' highest corners every 10 units (as 2003's
// straights), or the terrain's own surface (the triangles drawn) every 5.
static Real lineHeight(const Vector2 &bottom, const Vector2 &top, Real halfWidth, Bool surface)
{
	Int n = (Int)(2.0f * halfWidth / (surface ? 0.5f * MAP_XY_FACTOR : MAP_XY_FACTOR)) + 1;
	if (n < 2)
		n = 2;
	Real best = -1.0e30f;
	for (Int j = 0; j < n; ++j)
	{
		const Vector2 p = bottom + (top - bottom) * ((Real)j / (n - 1));
		const Real h = surface ? TheTerrainRenderObject->getHeightMapHeight(p.X, p.Y, NULL)
			: TheTerrainRenderObject->getMaxCellHeight(p.X, p.Y);
		if (h > best)
			best = h;
	}
	return best;
}

void R3DRoads::arcHeights(const Vector2 *top, const Vector2 *bottom, Int pieces, Real halfWidth, Real *z)
{
	// Ronin @feature 12/12/2026 DX9: each column over its own line, inner ones also over the lines halfway to their neighbours.
	Real cellMax[R3DRoadArc::MAX_PIECES + 1];
	Real surface[R3DRoadArc::MAX_PIECES + 1];
	Int k;
	for (k = 0; k <= pieces; ++k)
	{
		const Bool end = (k == 0 || k == pieces);
		cellMax[k] = -1.0e30f;
		surface[k] = -1.0e30f;
		for (Int line = (end ? 0 : -1); line <= (end ? 0 : 1); ++line)
		{
			const Vector2 lineTop = (line == 0) ? top[k] : (top[k] + top[k + line]) * 0.5f;
			const Vector2 lineBottom = (line == 0) ? bottom[k] : (bottom[k] + bottom[k + line]) * 0.5f;
			const Real c = lineHeight(lineBottom, lineTop, halfWidth, FALSE);
			const Real s = lineHeight(lineBottom, lineTop, halfWidth, TRUE);
			if (c > cellMax[k])
				cellMax[k] = c;
			if (s > surface[k])
				surface[k] = s;
		}
	}
	// Ronin @feature 12/12/2026 DX9: the ends = the straights' end columns (cell maxima); between, the terrain's own shape, lifted
	// as high as the straights float at each end (their cell maxima over the surface), blended along the bend: no step at the joins.
	z[0] = cellMax[0];
	z[pieces] = cellMax[pieces];
	const Real lift0 = (cellMax[0] > surface[0]) ? cellMax[0] - surface[0] : 0.0f;
	const Real lift1 = (cellMax[pieces] > surface[pieces]) ? cellMax[pieces] - surface[pieces] : 0.0f;
	for (k = 1; k < pieces; ++k)
		z[k] = surface[k] + lift0 + (lift1 - lift0) * (Real)k / (Real)pieces;
	R3DRoadArcHeights(z, pieces + 1, MAP_HEIGHT_SCALE * 1.1f);	// as loadFloat4PtSection's MAX_ERROR
}

void R3DRoads::setRoadBuffer(W3DRoadBuffer *roads) { s_roadBuffer = roads; }

void R3DRoads::forgetRoadBuffer(W3DRoadBuffer *roads)
{
	if (s_roadBuffer == roads)
		s_roadBuffer = NULL;
}

Bool R3DRoads::reloadRoads(void)
{
	if (s_roadBuffer == NULL)
		return FALSE;
	s_roadBuffer->loadRoads();
	return TRUE;
}

void R3DRoads::clearJoints(void)
{
	s_jointCount = 0;
}
Int R3DRoads::jointCount(void) { return s_jointCount; }

void R3DRoads::noteJoint(Real x, Real y, Int kind, Real turnDeg, Real radius, Int roadID)
{
	if (s_jointCount >= MAX_JOINTS)
		return;
	JointEntry &j = s_joints[s_jointCount++];
	j.x = x;
	j.y = y;
	j.kind = kind;
	j.turnDeg = turnDeg;
	j.radius = radius;
	j.roadID = roadID;
}

Bool R3DRoads::getJoint(Int i, Real *x, Real *y, Int *kind, Real *turnDeg, Real *radius, Int *roadID)
{
	if (i < 0 || i >= s_jointCount)
		return FALSE;
	const JointEntry &j = s_joints[i];
	*x = j.x;
	*y = j.y;
	*kind = j.kind;
	*turnDeg = j.turnDeg;
	*radius = j.radius;
	*roadID = j.roadID;
	return TRUE;
}

const char *R3DRoads::jointKindName(Int kind)
{
	static const char *names[JOINT_KINDS] = {
		"smooth arc", "straight on, no bend", "SHARP: a straight too short", "SHARP: marked angled (27 deg and up)",
		"SHARP: a hairpin (over 162 deg)", "SHARP: no room for an arc (straights too short)", "SHARP: road buffer full",
		"TEXTURE STARTS AGAIN (a road's first piece)", "FADE CAP (a road ending on another)",
		"JUNCTION TILE: Y (2003's painted piece, texture centre top)",
		"JUNCTION TILE: SWITCH / slanted T (2003's painted piece, texture centre bottom)",
		"JUNCTION TILE: T (2003's painted piece, texture right top)",
		"JUNCTION TILE: crossing (2003's painted piece, texture right bottom)" };
	return (kind >= 0 && kind < JOINT_KINDS) ? names[kind] : "?";
}

const char *R3DRoads::reliefName(Int i, Bool *found, Int *verts, Int *indices)
{
	if (i < 0 || i >= s_reliefCount)
		return "";
	if (found != NULL)
		*found = (s_reliefs[i].relief != NULL) ? TRUE : FALSE;
	if (verts != NULL)
		*verts = s_reliefs[i].verts;
	if (indices != NULL)
		*indices = s_reliefs[i].indices;
	return s_reliefs[i].name;
}
