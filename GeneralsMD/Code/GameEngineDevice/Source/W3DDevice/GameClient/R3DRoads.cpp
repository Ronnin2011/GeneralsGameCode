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
#include "GameClient/TerrainRoads.h"	// Ronin @feature 12/12/2026 DX9: a road type's texture, for its _RAILS map
#include <d3dx9.h>
#include <cstring>
#include <vector>

static IDirect3DVertexShader9	*s_vs = NULL;
static IDirect3DPixelShader9	*s_ps = NULL;
static Bool						s_triedShaders = FALSE;
static Bool						s_open = FALSE;
static Bool						s_enabled = TRUE;
static float					s_flags[4];	// c216: clouds, light map, this draw's relief map, v per u on a straight
// Ronin @bugfix 13/12/2026 DX9: the rails overlay's strip: +-0.25 x scale across holds the whole _RAILS map (v 0..1), along u
// as the road (1 / (4 x scale)) - v is 0.5 x 4 / 0.25 = 8 times as dense; Road_ps's POM and bump read that ratio.
static const float				RAILS_HALF_WIDTH = 0.25f;
static const float				RAILS_V_PER_U = 0.5f * 4.0f / RAILS_HALF_WIDTH;
// Ronin @feature 13/12/2026 DX9: POM on the road relief - a _NRM's alpha 1 = 1/56 of its texture's width above alpha 0 (the
// rule terrainhd `track` draws to: 41 cm on TRTrainTrack); x the panel's `roads pom` scale.
static const float				ROAD_RELIEF_DEPTH = 1.0f / 56.0f;
static float					s_pomScale = 1.0f;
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
	TextureClass *rails;				// its _RAILS map
	TextureClass *railsRelief;			// Ronin @feature 13/12/2026 DX9: the rails overlay's own relief (_RAILS_NRM)
	Bool edgesRead;
	Real edgeAbove, edgeBelow;			// its straight strip's visible edges, in v from its centre (0 = unreadable)
};
static ReliefEntry	s_reliefs[RELIEF_CACHE];
static Int			s_reliefCount = 0;

// Ronin @feature 12/12/2026 DX9: switches built from parts (the panel's `roads switches`), and each road type's rails overlay
// (its vertex buffer's last indices), set as the buffers load.
static Bool			s_builtSwitches = TRUE;
static Real			s_switchRadius = 0.0f;
enum { MAX_RAIL_BUFFERS = 32 };
struct RailsRange { DX8VertexBufferClass *vb; Int indices; };
static RailsRange	s_railRanges[MAX_RAIL_BUFFERS];
static Int			s_railRangeCount = 0;
// Ronin @bugfix 13/12/2026 DX9: each vertex's across direction in plan, a second stream for Road_ps's POM - per triangle it
// turned with each 5-degree piece of a bend and stepped the rails. A bend's pairs share u: the line between them is the across.
struct FramesEntry { DX8VertexBufferClass *vb; IDirect3DVertexBuffer9 *gpu; Int cap, count; };
static FramesEntry	s_frames[MAX_RAIL_BUFFERS];
static Int			s_framesCount = 0;
static Int			s_framesNext = 0;		// the slot a new buffer takes once all are used
static std::vector<float> s_frameCpu;		// x, y a vertex: the road type being loaded
static Int			s_frameFill = 0;
static IDirect3DVertexDeclaration9 *s_frameDecl = NULL;
static const FramesEntry *framesFor(DX8VertexBufferClass *vb);
// Ronin @feature 12/12/2026 DX9: each built switch by its pieces: its branch's texture turned round (its straight runs into it)
// and, a road merge's, where its top layer covers the main road's edge band (s: along the main road from the corner).
enum { MAX_SWITCHES = 256 };
struct BuiltSwitch
{
	const RoadSegment *under, *top;
	Bool rails, reversed, merge;
	RoadSegment *armFrom, *armTo;				// the main road: the arm the branch leaves, the arm it heads along
	Vector2 corner, dirFrom, dirTo, nFrom, nTo;	// dirFrom into the corner, dirTo out of it; n toward the branch
	Real sMouth, sGore, overlap, halfWidth;
	Vector2 goreLinePt, goreLineDir;			// the branch's inner edge line, half a band in: the patch's gore end follows it
};
static BuiltSwitch	s_switches[MAX_SWITCHES];
static Int			s_switchCount = 0;
static const Real	MERGE_BAND = 0.12f;	// the patch: the outer 12% of the half width (TwoLane's edge line + its dark row: 9%)
static const Real	MERGE_TAPER = 2.0f;	// over which the patch draws in to the texture's edge at the mouth and the gore
static const Real	MERGE_READ = 0.2f;	// how far back the patch reads across (1 = a mirror): the light band beside the line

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
	// Ronin @bugfix 13/12/2026 DX9: the road vertex (XYZ, DIFFUSE, UV1) + its across direction from stream 1 (Road_vs TEXCOORD1)
	static const D3DVERTEXELEMENT9 FRAME_DECL[] = {
		{ 0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
		{ 0, 12, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0 },
		{ 0, 16, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
		{ 1, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1 },
		D3DDECL_END() };
	if (FAILED(dev->CreateVertexDeclaration(FRAME_DECL, &s_frameDecl)))
		s_frameDecl = NULL;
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

// A road texture's maps by its name, loaded once: its relief map (_NRM) and its rails overlay (_RAILS).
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
	e.rails = loadSidecar(name, "_RAILS");
	e.railsRelief = (e.rails != NULL) ? loadSidecar(name, "_RAILS_NRM") : NULL;
	e.edgesRead = FALSE;
	e.edgeAbove = 0.0f;
	e.edgeBelow = 0.0f;
	if (e.rails != NULL)	// Ronin @feature 12/12/2026 DX9: filtered and wrapped as the road texture (RoadType::loadTexture)
	{
		e.rails->Get_Filter().Set_Mip_Mapping(TextureFilterClass::FILTER_TYPE_BEST);
		e.rails->Get_Filter().Set_U_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_REPEAT);
		e.rails->Get_Filter().Set_V_Addr_Mode(TextureFilterClass::TEXTURE_ADDRESS_REPEAT);
	}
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

	// Ronin @feature 13/12/2026 DX9: POM - c220 = the relief's height, the terrain's fade and switch; c221 = the camera (the view's
	// inverse; the road buffer is in world space).
	D3DXMATRIX viewInv;
	D3DXMatrixInverse(&viewInv, NULL, &view);
	const float eye[4] = { viewInv._41, viewInv._42, viewInv._43, 0.0f };
	const float pom[4] = { ROAD_RELIEF_DEPTH * s_pomScale, TheGlobalData->m_terrainPOMFadeStart, TheGlobalData->m_terrainPOMFadeEnd,
		(TheGlobalData->m_useTerrainPOM && s_pomScale > 0.0f) ? 1.0f : 0.0f };
	dev->SetPixelShaderConstantF(220, pom, 1);
	dev->SetPixelShaderConstantF(221, eye, 1);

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
	// Ronin @bugfix 13/12/2026 DX9: with the type's across directions as stream 1 when loaded (c223.x = 1), else the 2003 FVF.
	const FramesEntry *frames = framesFor(vb);
	const Bool haveFrames = (frames != NULL && frames->gpu != NULL && frames->count >= numVertices && s_frameDecl != NULL);
	if (haveFrames)
	{
		DX8Wrapper::BindLayoutDecl(s_frameDecl, "R3DRoads::draw");
		dev->SetStreamSource(1, frames->gpu, 0, 2 * sizeof(float));
	}
	else
		DX8Wrapper::BindLayoutFVF(DX8_FVF_XYZDUV1, "R3DRoads::draw");
	const float frameOn[4] = { haveFrames ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
	dev->SetPixelShaderConstantF(223, frameOn, 1);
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
	s_flags[3] = 1.0f;	// Ronin @bugfix 13/12/2026 DX9: a road's texels are square: v as dense as u
	dev->SetPixelShaderConstantF(216, s_flags, 1);

	dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, numVertices, 0, numIndices / 3);

	// Ronin @feature 12/12/2026 DX9: built switches' top layer, over everything of this type: a track's rails from its _RAILS map
	// (no relief), a road merge's cut branch from the road's own texture.
	Int railIndices = 0;
	for (Int i = 0; i < s_railRangeCount; ++i)
		if (s_railRanges[i].vb == vb)
			railIndices = s_railRanges[i].indices;
	ReliefEntry *maps = mapsFor(roadTexture->Get_Texture_Name().str());
	TextureClass *rails = (maps != NULL) ? maps->rails : NULL;
	if (railIndices < 3)
		return;
	if (rails == NULL)	// road merges' top layer: the road's own texture and relief, as bound
	{
		dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, numVertices, numIndices, railIndices / 3);
		return;
	}
	if (!rails->Is_Initialized())
		rails->Init();
	if (rails->Peek_D3D_Texture() == NULL)
		return;
	dev->SetTexture(0, rails->Peek_D3D_Texture());
	rails->Get_Filter().Apply(0);
	// Ronin @feature 13/12/2026 DX9: the rails lit as the track's own when the overlay has its relief (_RAILS_NRM), flat without
	TextureClass *railsRelief = maps->railsRelief;
	if (railsRelief != NULL && !railsRelief->Is_Initialized())
		railsRelief->Init();
	IDirect3DBaseTexture9 *railsReliefTex = (railsRelief != NULL) ? railsRelief->Peek_D3D_Texture() : NULL;
	dev->SetTexture(3, railsReliefTex);
	s_flags[2] = (railsReliefTex != NULL) ? 1.0f : 0.0f;
	s_flags[3] = RAILS_V_PER_U;
	dev->SetPixelShaderConstantF(216, s_flags, 1);
	dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0, numVertices, numIndices, railIndices / 3);
}

void R3DRoads::end(void)
{
	if (!s_open)
		return;
	s_open = FALSE;
	IDirect3DDevice9 *dev = DX8Wrapper::_Get_D3D_Device8();
	for (DWORD st = 0; st < 4; ++st)
		dev->SetTexture(st, NULL);
	dev->SetStreamSource(1, NULL, 0, 0);	// Ronin @bugfix 13/12/2026 DX9: the across directions' stream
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
		REF_PTR_RELEASE(s_reliefs[i].rails);
		REF_PTR_RELEASE(s_reliefs[i].railsRelief);
	}
	s_reliefCount = 0;
	s_railRangeCount = 0;
	for (Int i = 0; i < s_framesCount; ++i)	// Ronin @bugfix 13/12/2026 DX9: the across directions' buffers and layout
	{
		if (s_frames[i].gpu != NULL)
			s_frames[i].gpu->Release();
		s_frames[i].gpu = NULL;
		s_frames[i].vb = NULL;
	}
	s_framesCount = 0;
	s_framesNext = 0;
	if (s_frameDecl != NULL)
	{
		s_frameDecl->Release();
		s_frameDecl = NULL;
	}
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
void R3DRoads::setPomScale(Real k) { s_pomScale = (k > 0.0f) ? k : 0.0f; }
Real R3DRoads::pomScale(void) { return s_pomScale; }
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

// Ronin @feature 12/12/2026 DX9: track switches built from parts (R3DRoads.h, docs/Terrain_HD_Work.md 2q).
static const Real ROAD_STEP = 3.14159265f / 36.0f;		// a bend's steps: 5 degrees at most
static const Real RAD_TO_DEG = 180.0f / 3.14159265f;

Bool R3DRoads::builtSwitches(void) { return s_builtSwitches; }
void R3DRoads::setBuiltSwitches(Bool on) { s_builtSwitches = on; }
Real R3DRoads::switchRadius(void) { return s_switchRadius; }
void R3DRoads::setSwitchRadius(Real radius) { s_switchRadius = (radius > 0.0f) ? radius : 0.0f; }

// Ronin @bugfix 13/12/2026 DX9: a segment's vertices' across directions: an edge along which u stays (a bend's pair, a strip's
// end) gives it exactly; else the average of its triangles' v gradients. Oriented toward +v; Road_ps re-signs per triangle.
void R3DRoads::addFrames(RoadSegment *pRoad, Int firstVertex)
{
	if (firstVertex == 0)
		s_frameFill = 0;
	const Int nv = (pRoad != NULL) ? pRoad->GetNumVertex() : 0;
	const Int ni = (pRoad != NULL) ? pRoad->GetNumIndex() : 0;
	if (nv <= 0 || ni < 3 || firstVertex < 0)
		return;
	static std::vector<VertexFormatXYZDUV1> verts;
	static std::vector<UnsignedShort> idx;
	static std::vector<float> iso, tri;
	verts.resize(nv);
	idx.resize(ni);
	iso.assign(2 * nv, 0.0f);
	tri.assign(2 * nv, 0.0f);
	pRoad->GetVertices(&verts[0], nv);
	pRoad->GetIndices(&idx[0], ni, 0);
	for (Int t = 0; t + 2 < ni; t += 3)
	{
		const Int k[3] = { idx[t], idx[t + 1], idx[t + 2] };
		if (k[0] >= nv || k[1] >= nv || k[2] >= nv)
			continue;
		for (Int e = 0; e < 3; ++e)
		{
			const VertexFormatXYZDUV1 &p = verts[k[e]];
			const VertexFormatXYZDUV1 &q = verts[k[(e + 1) % 3]];
			const Real du = q.u1 - p.u1;
			const Real dv = q.v1 - p.v1;
			const Real dx = q.x - p.x;
			const Real dy = q.y - p.y;
			const Real len = sqrtf(dx * dx + dy * dy);
			if (len < 1e-4f || fabsf(dv) < 1e-6f || fabsf(du) * 64.0f > fabsf(dv))
				continue;
			const Real s = ((dv > 0.0f) ? 1.0f : -1.0f) / len;
			iso[2 * k[e]] += dx * s;
			iso[2 * k[e] + 1] += dy * s;
			iso[2 * k[(e + 1) % 3]] += dx * s;
			iso[2 * k[(e + 1) % 3] + 1] += dy * s;
		}
		const VertexFormatXYZDUV1 &a = verts[k[0]];
		const VertexFormatXYZDUV1 &b = verts[k[1]];
		const VertexFormatXYZDUV1 &c = verts[k[2]];
		const Real e1x = b.x - a.x, e1y = b.y - a.y, e2x = c.x - a.x, e2y = c.y - a.y;
		const Real det = e1x * e2y - e1y * e2x;
		if (fabsf(det) < 1e-8f)
			continue;
		const Real d1 = b.v1 - a.v1, d2 = c.v1 - a.v1;
		Real gx = (d1 * e2y - d2 * e1y) / det;
		Real gy = (d2 * e1x - d1 * e2x) / det;
		const Real gl = sqrtf(gx * gx + gy * gy);
		if (gl < 1e-12f)
			continue;
		gx /= gl;
		gy /= gl;
		for (Int j = 0; j < 3; ++j)
		{
			tri[2 * k[j]] += gx;
			tri[2 * k[j] + 1] += gy;
		}
	}
	if ((Int)s_frameCpu.size() < 2 * (firstVertex + nv))
		s_frameCpu.resize(2 * (firstVertex + nv) + 2048);
	for (Int i = 0; i < nv; ++i)
	{
		Real x = iso[2 * i], y = iso[2 * i + 1];
		Real l = sqrtf(x * x + y * y);
		if (l < 1e-6f)
		{
			x = tri[2 * i];
			y = tri[2 * i + 1];
			l = sqrtf(x * x + y * y);
		}
		const Real inv = (l < 1e-6f) ? 0.0f : 1.0f / l;	// (0, 0): Road_ps takes the triangle's own
		s_frameCpu[2 * (firstVertex + i)] = x * inv;
		s_frameCpu[2 * (firstVertex + i) + 1] = y * inv;
	}
	if (firstVertex + nv > s_frameFill)
		s_frameFill = firstVertex + nv;
}

// Ronin @bugfix 13/12/2026 DX9: the road type's across directions into its stream-1 buffer (the wrapper's pool: kept over a reset).
static void commitFrames(DX8VertexBufferClass *vb)
{
	const Int n = s_frameFill;
	s_frameFill = 0;
	IDirect3DDevice9 *dev = DX8Wrapper::_Get_D3D_Device8();
	if (vb == NULL || dev == NULL)
		return;
	FramesEntry *e = NULL;
	for (Int i = 0; i < s_framesCount && e == NULL; ++i)
		if (s_frames[i].vb == vb)
			e = &s_frames[i];
	if (e == NULL)
	{
		if (n <= 0)
			return;
		if (s_framesCount < MAX_RAIL_BUFFERS)
			e = &s_frames[s_framesCount++];
		else
		{
			e = &s_frames[s_framesNext];
			s_framesNext = (s_framesNext + 1) % MAX_RAIL_BUFFERS;
		}
		e->vb = vb;
	}
	e->count = 0;
	if (n <= 0)
		return;
	if (e->gpu != NULL && e->cap < n)
	{
		e->gpu->Release();
		e->gpu = NULL;
	}
	// Ronin @bugfix 13/12/2026 DX9: the wrapper's pool - 9Ex refuses MANAGED (default + dynamic there, kept over its reset)
	DWORD usage = D3DUSAGE_WRITEONLY;
	const D3DPOOL pool = DX8Wrapper::_Get_Managed_Pool(D3DPOOL_MANAGED, &usage);
	if (e->gpu == NULL)
	{
		const Int cap = (TheGlobalData != NULL && TheGlobalData->m_maxRoadVertex + 4 > n) ? TheGlobalData->m_maxRoadVertex + 4 : n;
		if (FAILED(dev->CreateVertexBuffer(cap * 2 * sizeof(float), usage, 0, pool, &e->gpu, NULL)))
		{
			e->gpu = NULL;
			return;
		}
		e->cap = cap;
	}
	void *p = NULL;
	if (FAILED(e->gpu->Lock(0, n * 2 * sizeof(float), &p, (usage & D3DUSAGE_DYNAMIC) ? D3DLOCK_DISCARD : 0)) || p == NULL)
		return;
	memcpy(p, &s_frameCpu[0], n * 2 * sizeof(float));
	e->gpu->Unlock();
	e->count = n;
}

static const FramesEntry *framesFor(DX8VertexBufferClass *vb)
{
	for (Int i = 0; i < s_framesCount; ++i)
		if (s_frames[i].vb == vb)
			return &s_frames[i];
	return NULL;
}

void R3DRoads::setRails(DX8VertexBufferClass *vb, Int numIndices)
{
	commitFrames(vb);	// Ronin @bugfix 13/12/2026 DX9: called once a type's buffers are loaded: its across directions too
	for (Int i = 0; i < s_railRangeCount; ++i)
		if (s_railRanges[i].vb == vb)
		{
			s_railRanges[i].indices = numIndices;
			return;
		}
	if (numIndices > 0 && s_railRangeCount < MAX_RAIL_BUFFERS)
	{
		s_railRanges[s_railRangeCount].vb = vb;
		s_railRanges[s_railRangeCount].indices = numIndices;
		++s_railRangeCount;
	}
}

// A road type has a rails overlay: its texture's <name>_RAILS (Art/Textures) - the switches of it are built from parts.
static Bool railsForRoad(Int uniqueID)
{
	if (TheTerrainRoads == NULL)
		return FALSE;
	for (TerrainRoadType *t = TheTerrainRoads->firstRoad(); t != NULL; t = TheTerrainRoads->nextRoad(t))
		if ((Int)t->getID() == uniqueID)
		{
			ReliefEntry *e = mapsFor(t->getTexture().str());
			return (e != NULL && e->rails != NULL) ? TRUE : FALSE;
		}
	return FALSE;
}

// The end of seg at loc, and its far end; FALSE = neither end is there.
static Bool endAt(RoadSegment &seg, const Vector2 &loc, TRoadPt **at, TRoadPt **other)
{
	if (seg.m_pt1.loc == loc)
	{
		*at = &seg.m_pt1;
		*other = &seg.m_pt2;
		return TRUE;
	}
	if (seg.m_pt2.loc == loc)
	{
		*at = &seg.m_pt2;
		*other = &seg.m_pt1;
		return TRUE;
	}
	return FALSE;
}

// An end moved to at, square across its road (dir: along it, either way), its top kept on the side it was.
static void squareEnd(TRoadPt &pt, const Vector2 &at, const Vector2 &dir, Real halfWidth)
{
	const Vector2 n(-dir.Y, dir.X);
	const Real side = (Vector2::Dot_Product(pt.top - pt.loc, n) >= 0.0f) ? halfWidth : -halfWidth;
	pt.loc = at;
	pt.top = at + n * side;
	pt.bottom = at - n * side;
	pt.count = 0;
	pt.last = true;
}

// A piece laid here, its tops left of travel: like = the road it belongs to.
static void newPiece(RoadSegment &piece, const RoadSegment &like, TCorner type, const Vector2 &start, const Vector2 &leftStart,
	const Vector2 &end, const Vector2 &leftEnd, Real radius, Real halfWidth)
{
	TRoadPt pt;
	pt.count = 0;
	pt.last = true;
	pt.multi = false;
	pt.isAngled = false;
	pt.isJoin = false;
	pt.loc = start;
	pt.top = start + leftStart * halfWidth;
	pt.bottom = start - leftStart * halfWidth;
	piece.m_pt1 = pt;
	pt.loc = end;
	pt.top = end + leftEnd * halfWidth;
	pt.bottom = end - leftEnd * halfWidth;
	piece.m_pt2 = pt;
	piece.m_type = type;
	piece.m_curveRadius = radius;
	piece.m_scale = like.m_scale;
	piece.m_widthInTexture = like.m_widthInTexture;
	piece.m_uniqueID = like.m_uniqueID;
}

// How far p lies along the main road from the corner: - on the arm the branch leaves, + on the other.
static Real alongMain(const BuiltSwitch &w, const Vector2 &p)
{
	const Vector2 r = p - w.corner;
	const Real to = Vector2::Dot_Product(r, w.dirTo);
	return (to >= 0.0f) ? to : Vector2::Dot_Product(r, w.dirFrom);
}

Bool R3DRoads::buildSwitch(RoadSegment *roads, Int *numRoads, Int maxRoads, const Vector2 &loc, Int ndxA, Int ndxB, Int ndxC)
{
	if (!s_smoothBends || !s_builtSwitches || roads == NULL || *numRoads + 3 + 64 >= maxRoads || s_switchCount >= MAX_SWITCHES)
		return FALSE;
	if (ndxA == ndxB || ndxA == ndxC || ndxB == ndxC)	// a road looping back onto itself
		return FALSE;
	RoadSegment &segC = roads[ndxC];
	const Bool rails = railsForRoad(segC.m_uniqueID);	// a track: its rails on top; a road: a merge
	TRoadPt *atA = NULL, *farA = NULL, *atB = NULL, *farB = NULL, *atC = NULL, *farC = NULL;
	if (!endAt(roads[ndxA], loc, &atA, &farA) || !endAt(roads[ndxB], loc, &atB, &farB) || !endAt(segC, loc, &atC, &farC))
		return FALSE;
	Vector2 vA = farA->loc - loc;
	Vector2 vB = farB->loc - loc;
	Vector2 c = farC->loc - loc;
	const Real lenA = vA.Length();
	const Real lenB = vB.Length();
	const Real lenC = c.Length();
	if (lenA < MIN_ROAD_SEGMENT || lenB < MIN_ROAD_SEGMENT || lenC < MIN_ROAD_SEGMENT)
		return FALSE;
	vA /= lenA;
	vB /= lenB;
	c /= lenC;
	const Real halfWidth = segC.m_scale * segC.m_widthInTexture / 2.0f;

	// The branch heads along the main arm nearer its own direction; it leaves the main track on the other one, before the
	// corner, on an arc (3 road widths unless the panel says).
	const Bool headsAlongA = Vector2::Dot_Product(vA, c) >= Vector2::Dot_Product(vB, c);
	const Vector2 vFrom = headsAlongA ? vB : vA;
	const Real lenFrom = headsAlongA ? lenB : lenA;
	const Real radius = (s_switchRadius > 0.0f) ? s_switchRadius : 6.0f * halfWidth;
	R3DRoadArc arc;
	const Int pieces = R3DRoadArcBuild(arc, loc, -vFrom, c, lenFrom, lenC, radius, halfWidth, ROAD_STEP);
	if (pieces == 0)
		return FALSE;
	// then straight on until it clears the main track (half the branch's straight at most: the rest is its far bend's)
	const Vector2 arcEnd = arc.loc[pieces];
	const Real tail = R3DRoadClearance(arcEnd, c, loc, farA->loc, farB->loc, 2.0f * halfWidth,
		0.5f * lenC - (arcEnd - loc).Length());
	const Vector2 clear = arcEnd + c * tail;

	// The main track through the corner, A in and B out: an arc as any bend, or straight on; bending hard = 2003's tile.
	R3DRoadArc mainArc;
	const Int mainPieces = R3DRoadArcBuild(mainArc, loc, -vA, vB, lenA, lenB, roads[ndxA].m_curveRadius * roads[ndxA].m_scale,
		halfWidth, ROAD_STEP);
	if (mainPieces == 0 && mainArc.why != R3DRoadArc::STRAIGHT_ON)
		return FALSE;
	if (!rails && mainPieces > 0 && mainArc.turn * RAD_TO_DEG > 10.0f)	// a merge's band follows the main road's line
		return FALSE;

	squareEnd(*atC, clear, c, halfWidth);
	if (mainPieces > 0)
	{
		squareEnd(*atA, mainArc.loc[0], vA, halfWidth);
		squareEnd(*atB, mainArc.loc[mainPieces], vB, halfWidth);
		newPiece(roads[(*numRoads)++], roads[ndxA], CURVE, mainArc.loc[0], mainArc.left[0], mainArc.loc[mainPieces],
			mainArc.left[mainPieces], mainArc.radius, halfWidth);
		noteJoint(loc.X, loc.Y, JOINT_ARC, mainArc.turn * RAD_TO_DEG, mainArc.radius, roads[ndxA].m_uniqueID);
	}
	else
	{
		squareEnd(*atA, loc, vA, halfWidth);
		squareEnd(*atB, loc, vB, halfWidth);
	}
	const Vector2 leftEnd(-c.Y, c.X);
	BuiltSwitch &w = s_switches[s_switchCount++];
	w.under = &roads[*numRoads];
	newPiece(roads[(*numRoads)++], segC, SWITCH_UNDER, arc.loc[0], arc.left[0], clear, leftEnd, arc.radius, halfWidth);
	w.top = &roads[*numRoads];
	newPiece(roads[(*numRoads)++], segC, SWITCH_RAILS, arc.loc[0], arc.left[0], clear, leftEnd, arc.radius, halfWidth);
	w.rails = rails;
	w.reversed = (atC == &segC.m_pt2) ? TRUE : FALSE;	// the branch's straight runs into the switch: u and v the other way
	w.merge = FALSE;
	w.armFrom = &roads[headsAlongA ? ndxB : ndxA];
	w.armTo = &roads[headsAlongA ? ndxA : ndxB];
	w.corner = loc;
	w.dirFrom = -vFrom;
	w.dirTo = headsAlongA ? vA : vB;
	w.nFrom.Set(-w.dirFrom.Y, w.dirFrom.X);
	if (Vector2::Dot_Product(w.nFrom, c) < 0.0f)
		w.nFrom = -w.nFrom;
	w.nTo.Set(-w.dirTo.Y, w.dirTo.X);
	if (Vector2::Dot_Product(w.nTo, w.nFrom) < 0.0f)
		w.nTo = -w.nTo;
	w.halfWidth = halfWidth;
	w.overlap = (mainPieces > 0) ? halfWidth * tanf(mainArc.turn) + 1.0f : 0.0f;	// a bent main road: its strips overlap
	R3DRoadPath path;
	Vector2 mouth, gore;
	if (!rails && R3DRoadSwitchPath(path, arc.loc[0], arc.left[0], clear, leftEnd, arc.radius, ROAD_STEP, MAP_XY_FACTOR) > 0 &&
		R3DRoadEdgeCrossing(path, halfWidth, loc, w.nFrom, w.dirTo, w.nTo, true, 1.1f * halfWidth, mouth) > 0)
	{
		// a road: the main road's edge band covered from the mouth (the branch's outer edge off it) to the gore (its inner edge)
		const Int kg = R3DRoadEdgeCrossing(path, halfWidth, loc, w.nFrom, w.dirTo, w.nTo, false, halfWidth, gore);	// 0: its end
		const Int kc = (kg > 0) ? kg : path.columns - 1;
		const Vector2 e1 = path.loc[kc] + path.left[kc] * halfWidth;
		const Vector2 e2 = path.loc[kc] - path.left[kc] * halfWidth;
		const Bool innerLeft = (R3DRoadOffMain(e1, loc, w.nFrom, w.dirTo, w.nTo) < R3DRoadOffMain(e2, loc, w.nFrom, w.dirTo, w.nTo))
			? TRUE : FALSE;
		w.goreLineDir.Set(path.left[kc].Y, -path.left[kc].X);
		w.goreLinePt = gore + path.left[kc] * ((innerLeft ? -0.5f : 0.5f) * MERGE_BAND * halfWidth);	// into the branch
		w.sMouth = alongMain(w, mouth);
		w.sGore = alongMain(w, gore);
		w.merge = (w.sGore > w.sMouth) ? TRUE : FALSE;
	}
	noteJoint(loc.X, loc.Y, rails ? JOINT_SWITCH_BUILT : JOINT_MERGE_BUILT, arc.turn * RAD_TO_DEG, arc.radius, segC.m_uniqueID);
	return TRUE;
}

// A built switch's branch from its piece: the arc from its start, then straight to its end.
static Int switchPath(RoadSegment *pRoad, R3DRoadPath &path)
{
	Vector2 leftStart = pRoad->m_pt1.top - pRoad->m_pt1.loc;
	Vector2 leftEnd = pRoad->m_pt2.top - pRoad->m_pt2.loc;
	leftStart.Normalize();
	leftEnd.Normalize();
	return R3DRoadSwitchPath(path, pRoad->m_pt1.loc, leftStart, pRoad->m_pt2.loc, leftEnd, pRoad->m_curveRadius, ROAD_STEP,
		MAP_XY_FACTOR);
}

Real R3DRoads::switchLength(RoadSegment *pRoad)
{
	R3DRoadPath path;
	return (pRoad != NULL && switchPath(pRoad, path) > 0) ? path.length : 0.0f;
}

// Ronin @feature 12/12/2026 DX9: a row of the texture at least half opaque, on average.
static Bool rowOpaque(const D3DLOCKED_RECT &lock, UINT width, Int row)
{
	const DWORD *px = (const DWORD *)((const char *)lock.pBits + row * lock.Pitch);
	UINT sum = 0;
	for (UINT x = 0; x < width; ++x)
		sum += px[x] >> 24;
	return (sum >= 128 * width) ? TRUE : FALSE;
}

// Ronin @feature 12/12/2026 DX9: how far a road texture's straight strip (v 85/512) stays opaque above and below its centre:
// the road's visible edges (TRTwoLane: 57 rows of 512, its half width 57.6). Read through the lockable copy, as R3DSkyCube.
static void readStripEdges(ReliefEntry &e)
{
	IDirect3DDevice9 *dev = DX8Wrapper::_Get_D3D_Device8();
	WW3DAssetManager *assets = WW3DAssetManager::Get_Instance();
	TextureClass *tex = (dev != NULL && assets != NULL) ? assets->Get_Texture(e.name) : NULL;
	if (tex == NULL)
		return;
	if (!tex->Is_Initialized())
		tex->Init();
	IDirect3DTexture9 *d3d = tex->Is_Missing_Texture() ? NULL : tex->Peek_Lockable_Texture(false);
	IDirect3DSurface9 *src = NULL, *plain = NULL;
	D3DSURFACE_DESC desc;
	D3DLOCKED_RECT lock;
	if (d3d != NULL && SUCCEEDED(d3d->GetSurfaceLevel(0, &src)) && SUCCEEDED(src->GetDesc(&desc)) &&
		SUCCEEDED(dev->CreateOffscreenPlainSurface(desc.Width, desc.Height, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &plain, NULL)) &&
		SUCCEEDED(D3DXLoadSurfaceFromSurface(plain, NULL, NULL, src, NULL, NULL, D3DX_FILTER_NONE, 0)) &&
		SUCCEEDED(plain->LockRect(&lock, NULL, D3DLOCK_READONLY)))
	{
		const Int rows = (Int)desc.Height;
		const Int centre = (Int)(85.0f / 512.0f * (Real)rows);	// the row the centre line starts
		Int r = centre - 1;
		while (r >= 0 && rowOpaque(lock, desc.Width, r))
			--r;
		e.edgeAbove = 85.0f / 512.0f - (Real)(r + 1) / (Real)rows;
		r = centre;
		while (r < rows && rowOpaque(lock, desc.Width, r))
			++r;
		e.edgeBelow = (Real)r / (Real)rows - 85.0f / 512.0f;
		plain->UnlockRect();
	}
	if (plain != NULL)
		plain->Release();
	if (src != NULL)
		src->Release();
	REF_PTR_RELEASE(tex);
}

// A road type's strip edges (v from its centre), read once a texture; FALSE = unreadable.
static Bool stripEdges(Int uniqueID, Real *above, Real *below)
{
	ReliefEntry *e = NULL;
	if (TheTerrainRoads != NULL)
		for (TerrainRoadType *t = TheTerrainRoads->firstRoad(); t != NULL && e == NULL; t = TheTerrainRoads->nextRoad(t))
			if ((Int)t->getID() == uniqueID)
				e = mapsFor(t->getTexture().str());
	if (e == NULL)
		return FALSE;
	if (!e->edgesRead)
	{
		e->edgesRead = TRUE;
		readStripEdges(*e);
	}
	*above = e->edgeAbove;
	*below = e->edgeBelow;
	return (e->edgeAbove > 0.0f && e->edgeBelow > 0.0f) ? TRUE : FALSE;
}

// Ronin @feature 12/12/2026 DX9: an arm of the main road as W3DRoadBuffer::loadFloat4PtSection laid it: its texture mapping and
// its columns (a bottom and a top vertex each, by U), for a merge's patch.
enum { ARM_COLUMNS = MAX_SEG_VERTEX / 2 };
struct ArmMap
{
	TRoadSegInfo info;
	Vector2 along, across;	// unit: the arm's U and V
	Int columns;
	Real ub[ARM_COLUMNS], vb[ARM_COLUMNS], ut[ARM_COLUMNS], vt[ARM_COLUMNS], z[ARM_COLUMNS];
};

static Bool armMap(RoadSegment *arm, ArmMap &m)
{
	m.columns = 0;
	if (arm == NULL || arm->m_type != SEGMENT)
		return FALSE;
	arm->GetRoadSegInfo(&m.info);
	m.along = m.info.roadVector;
	m.across = m.info.roadNormal;
	if (m.along.Length() < 0.01f || m.across.Length() < 0.01f)
		return FALSE;
	m.along.Normalize();
	m.across.Normalize();
	static VertexFormatXYZDUV1 verts[MAX_SEG_VERTEX];
	const Int n = arm->GetVertices(verts, arm->GetNumVertex());
	for (Int k = 0; 2 * k + 1 < n; ++k)
	{
		const Vector2 bottom(verts[2 * k].x - m.info.loc.X, verts[2 * k].y - m.info.loc.Y);
		const Vector2 top(verts[2 * k + 1].x - m.info.loc.X, verts[2 * k + 1].y - m.info.loc.Y);
		m.ub[k] = Vector2::Dot_Product(bottom, m.along);
		m.vb[k] = Vector2::Dot_Product(bottom, m.across);
		m.ut[k] = Vector2::Dot_Product(top, m.along);
		m.vt[k] = Vector2::Dot_Product(top, m.across);
		m.z[k] = verts[2 * k].z;
		m.columns = k + 1;
	}
	return (m.columns >= 2) ? TRUE : FALSE;
}

// Column k's U where it crosses V (a column leans where the arm's far end is mitred).
static Real columnU(const ArmMap &m, Int k, Real v)
{
	const Real dv = m.vt[k] - m.vb[k];
	return (fabsf(dv) > 0.001f) ? m.ub[k] + (m.ut[k] - m.ub[k]) * (v - m.vb[k]) / dv : 0.5f * (m.ub[k] + m.ut[k]);
}

// The main road's height at (u, v) as drawn: between its columns; past its ends, the end column's.
static Real armHeight(const ArmMap &m, Real u, Real v)
{
	Real prevU = columnU(m, 0, v);
	if (u <= prevU)
		return m.z[0];
	for (Int k = 1; k < m.columns; ++k)
	{
		const Real cu = columnU(m, k, v);
		if (u <= cu)
			return (cu - prevU > 0.001f) ? m.z[k - 1] + (m.z[k] - m.z[k - 1]) * (u - prevU) / (cu - prevU) : m.z[k];
		prevU = cu;
	}
	return m.z[m.columns - 1];
}

// t into the ascending columns s, between its ends: the count after.
static Int insertColumn(Real *s, Int cols, Int maxCols, Real t)
{
	if (cols >= maxCols || t <= s[0] || t >= s[cols - 1])
		return cols;
	Int k = cols;
	while (s[k - 1] > t)	// s[0] < t: stops by k = 1
	{
		s[k] = s[k - 1];
		--k;
	}
	s[k] = t;
	return cols + 1;
}

// Where the line along dir at offset y (from the corner, toward n) crosses the branch's gore line; fallback if near parallel.
static Real alongGoreLine(const BuiltSwitch &w, const Vector2 &dir, const Vector2 &n, Real y, Real fallback)
{
	const Vector2 r = w.goreLinePt - w.corner - n * y;
	const Real den = dir.X * w.goreLineDir.Y - dir.Y * w.goreLineDir.X;
	if (fabsf(den) < 0.05f)
		return fallback;
	return (r.X * w.goreLineDir.Y - r.Y * w.goreLineDir.X) / den;
}

// A merge's patch along one arm, s0 to s1 (along dir from the corner): MERGE_BAND in to the half width toward n (the line's soft
// fringe too), drawn in to the texture's edge (v) over MERGE_TAPER at the mouth and gore; its gore end along the branch's line.
static void mergeStrip(const ArmMap &m, const BuiltSwitch &w, const Vector2 &dir, const Vector2 &n, Real s0, Real s1,
	Real edgeAbove, Real edgeBelow, VertexFormatXYZDUV1 *vb, Int &numVb, UnsignedShort *ib, Int &numIb)
{
	enum { MAX_STRIP = 80 };
	if (s1 - s0 < 0.01f || m.columns < 2)
		return;
	const Bool taper0 = (s0 <= w.sMouth + 0.01f) ? TRUE : FALSE;	// the mouth and the gore, not where two strips meet
	const Bool taper1 = (s1 >= w.sGore - 0.01f) ? TRUE : FALSE;
	const Real inner = w.halfWidth * (1.0f - MERGE_BAND);
	const Real side = (Vector2::Dot_Product(m.across, n) >= 0.0f) ? 1.0f : -1.0f;
	const Bool outerLeft = (n.Y * dir.X - n.X * dir.Y >= 0.0f) ? TRUE : FALSE;	// n against left of travel (-dir.Y, dir.X)
	const Real perUnit = 1.0f / (4.0f * m.info.scale);
	const Real edgeV = (side > 0.0f) ? edgeAbove : edgeBelow;	// toward n: the rows above the centre (smaller v) or below
	const Real edge = (edgeV > 0.0f && edgeV / perUnit < w.halfWidth) ? edgeV / perUnit : w.halfWidth;
	// the gore end slants along the branch's inner line, so the main road's edge line runs on into it
	Real endIn = s1, endOut = s1;
	if (taper1)
	{
		endIn = alongGoreLine(w, dir, n, inner, s1);
		endOut = alongGoreLine(w, dir, n, edge, s1);
		if (endIn < s0 + 0.01f || endIn > s1 + w.halfWidth || endOut < s0 + 0.01f || endOut > s1 + w.halfWidth)
			endIn = endOut = s1;
	}
	const Real last = (endIn < endOut) ? endIn : endOut;
	Real s[MAX_STRIP];
	Int cols = 0;
	s[cols++] = s0;
	const Bool forward = (Vector2::Dot_Product(m.along, dir) >= 0.0f) ? TRUE : FALSE;
	for (Int i = 0; i < m.columns && cols < MAX_STRIP - 3; ++i)
	{
		const Int k = forward ? i : m.columns - 1 - i;
		const Vector2 mid = m.info.loc + m.along * (0.5f * (m.ub[k] + m.ut[k])) + m.across * (0.5f * (m.vb[k] + m.vt[k]));
		const Real sk = Vector2::Dot_Product(mid - w.corner, dir);
		if (sk > s[cols - 1] + 0.5f && sk < last - 0.5f)
			s[cols++] = sk;
	}
	s[cols++] = last;
	if (taper0)
		cols = insertColumn(s, cols, MAX_STRIP, s0 + MERGE_TAPER);
	if (taper1)
		cols = insertColumn(s, cols, MAX_STRIP, last - MERGE_TAPER);
	if (numVb + 2 * cols > MAX_SEG_VERTEX || numIb + 6 * (cols - 1) > MAX_SEG_INDEX)
		return;
	const Int base = numVb;
	Int k;
	for (k = 0; k < cols; ++k)
	{
		Real f = 1.0f;	// 0 at a tapered end: the texture's edge; 1: the half width
		if (taper0 && (s[k] - s0) / MERGE_TAPER < f)
			f = (s[k] - s0) / MERGE_TAPER;
		if (taper1 && (last - s[k]) / MERGE_TAPER < f)
			f = (last - s[k]) / MERGE_TAPER;
		const Real outer = edge + (w.halfWidth - edge) * f;
		for (Int e = 0; e < 2; ++e)	// as loadSwitch: right of travel, then left
		{
			const Bool isOuter = ((e == 1) == (outerLeft != FALSE)) ? TRUE : FALSE;
			const Real sv = (taper1 && k == cols - 1) ? (isOuter ? endOut : endIn) : s[k];
			const Vector2 p = w.corner + dir * sv + n * (isOuter ? outer : inner);
			const Real u = Vector2::Dot_Product(p - m.info.loc, m.along);
			const Real v = Vector2::Dot_Product(p - m.info.loc, m.across);
			VertexFormatXYZDUV1 &out = vb[numVb++];
			out.x = p.X;
			out.y = p.Y;
			out.z = armHeight(m, u, v);
			out.diffuse = 0;
			out.u1 = m.info.uOffset + u * perUnit;
			out.v1 = m.info.vOffset - (side * inner * (1.0f + MERGE_READ) - MERGE_READ * v) * perUnit;	// seamless at inner
		}
	}
	for (k = 0; k + 1 < cols; ++k)
	{
		ib[numIb++] = (UnsignedShort)(base + 2 * k + 1);
		ib[numIb++] = (UnsignedShort)(base + 2 * k);
		ib[numIb++] = (UnsignedShort)(base + 2 * k + 2);
		ib[numIb++] = (UnsignedShort)(base + 2 * k + 1);
		ib[numIb++] = (UnsignedShort)(base + 2 * k + 2);
		ib[numIb++] = (UnsignedShort)(base + 2 * k + 3);
	}
}

// A road merge's top layer: the main road's edge band from the mouth to the gore in its own texture - the edge line opens
// where the branch (under the main road) joins. A strip on each arm the stretch reaches.
static void loadMerge(RoadSegment *pRoad, const BuiltSwitch &w)
{
	static ArmMap from, to;
	static VertexFormatXYZDUV1 vb[MAX_SEG_VERTEX];
	static UnsignedShort ib[MAX_SEG_INDEX];
	Int numVb = 0, numIb = 0;
	Real above = 0.0f, below = 0.0f;
	stripEdges(pRoad->m_uniqueID, &above, &below);	// unreadable: the half width
	if (w.merge && w.sMouth < 0.0f && armMap(w.armFrom, from))
		mergeStrip(from, w, w.dirFrom, w.nFrom, w.sMouth, (w.sGore < w.overlap) ? w.sGore : w.overlap, above, below, vb, numVb,
			ib, numIb);
	if (w.merge && w.sGore > 0.0f && armMap(w.armTo, to))
		mergeStrip(to, w, w.dirTo, w.nTo, (w.sMouth > -w.overlap) ? w.sMouth : -w.overlap, w.sGore, above, below, vb, numVb,
			ib, numIb);
	if (w.armFrom != NULL)
	{
		TRoadSegInfo info;
		w.armFrom->GetRoadSegInfo(&info);
		pRoad->SetRoadSegInfo(&info);
	}
	pRoad->SetVertexBuffer(vb, numVb);
	pRoad->SetIndexBuffer(ib, numIb);
}

void R3DRoads::loadSwitch(RoadSegment *pRoad, Real uOffset, Bool topLayer)
{
	const BuiltSwitch *w = NULL;
	for (Int i = 0; pRoad != NULL && i < s_switchCount && w == NULL; ++i)
		if (s_switches[i].under == pRoad || s_switches[i].top == pRoad)
			w = &s_switches[i];
	if (topLayer && w != NULL && !w->rails)
	{
		loadMerge(pRoad, *w);
		return;
	}
	const Bool rails = topLayer;	// a track's top layer: the rails alone
	R3DRoadPath path;
	const Int n = (pRoad != NULL) ? switchPath(pRoad, path) : 0;
	if (n < 2)
		return;
	const Real halfWidth = pRoad->m_widthInTexture * pRoad->m_scale / 2.0f;
	const Real perUnit = 1.0f / (4.0f * pRoad->m_scale);	// texture per world unit (W3DRoadBuffer::loadArc)
	Vector2 top[R3DRoadPath::MAX_COLUMNS];
	Vector2 bottom[R3DRoadPath::MAX_COLUMNS];
	Real z[R3DRoadPath::MAX_COLUMNS];
	Int k;
	for (k = 0; k < n; ++k)
	{
		top[k] = path.loc[k] + path.left[k] * halfWidth;
		bottom[k] = path.loc[k] - path.left[k] * halfWidth;
	}
	arcHeights(top, bottom, n - 1, halfWidth, z);	// the whole width's ground, the rails' too: both lie the same

	// the gravel strip as the road's (v 85/512), or the rails alone: the _RAILS map's 64 rows across +-0.25 x scale
	const Real drawHalf = rails ? RAILS_HALF_WIDTH * pRoad->m_scale : halfWidth;
	const Real vCentre = rails ? 0.5f : 85.0f / 512.0f;
	const Real vHalf = rails ? 0.5f : halfWidth * perUnit;
	// the branch's straight runs into it: u and v both the other way, as that straight's (u still meets it at the end)
	const Bool reversed = (w != NULL && w->reversed) ? TRUE : FALSE;
	const Real vSign = reversed ? -1.0f : 1.0f;
	const Real FLOAT_AMOUNT = MAP_HEIGHT_SCALE / 8;
	VertexFormatXYZDUV1 vb[2 * R3DRoadPath::MAX_COLUMNS];
	UnsignedShort ib[6 * R3DRoadPath::MAX_COLUMNS];
	for (k = 0; k < n; ++k)
	{
		const Real u = uOffset + (reversed ? 2.0f * path.length - path.along[k] : path.along[k]) * perUnit;
		const Vector2 lo = path.loc[k] - path.left[k] * drawHalf;
		const Vector2 hi = path.loc[k] + path.left[k] * drawHalf;
		VertexFormatXYZDUV1 &b = vb[2 * k];
		b.x = lo.X;
		b.y = lo.Y;
		b.z = z[k] + FLOAT_AMOUNT;
		b.diffuse = 0;
		b.u1 = u;
		b.v1 = vCentre + vSign * vHalf;
		VertexFormatXYZDUV1 &t = vb[2 * k + 1];
		t.x = hi.X;
		t.y = hi.Y;
		t.z = z[k] + FLOAT_AMOUNT;
		t.diffuse = 0;
		t.u1 = u;
		t.v1 = vCentre - vSign * vHalf;
	}
	for (k = 0; k < n - 1; ++k)	// as W3DRoadBuffer::loadArc: 2 triangles a step
	{
		ib[6 * k + 0] = (UnsignedShort)(2 * k + 1);
		ib[6 * k + 1] = (UnsignedShort)(2 * k);
		ib[6 * k + 2] = (UnsignedShort)(2 * k + 2);
		ib[6 * k + 3] = (UnsignedShort)(2 * k + 1);
		ib[6 * k + 4] = (UnsignedShort)(2 * k + 2);
		ib[6 * k + 5] = (UnsignedShort)(2 * k + 3);
	}
	TRoadSegInfo info;
	info.loc = pRoad->m_pt1.loc;
	info.roadNormal = path.left[0] * halfWidth;
	info.roadVector = pRoad->m_pt2.loc - pRoad->m_pt1.loc;
	info.corners[bottomLeft] = bottom[0];
	info.corners[bottomRight] = bottom[n - 1];
	info.corners[topLeft] = top[0];
	info.corners[topRight] = top[n - 1];
	info.uOffset = uOffset;
	info.vOffset = vCentre;
	info.scale = pRoad->m_scale;
	pRoad->SetRoadSegInfo(&info);
	pRoad->SetVertexBuffer(vb, 2 * n);
	pRoad->SetIndexBuffer(ib, 6 * (n - 1));
}

void R3DRoads::clearJoints(void)
{
	s_jointCount = 0;
	s_switchCount = 0;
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
		"JUNCTION TILE: crossing (2003's painted piece, texture right bottom)",
		"SWITCH BUILT from parts (the branch's arc)",
		"MERGE BUILT from parts (the branch's arc)" };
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
