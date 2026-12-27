/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// W3DSmudge.cpp ////////////////////////////////////////////////////////////////////////////////
// Smudge System implementation
// Author: Mark Wilczynski, June 2003
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "Lib/BaseType.h"
#include "WWLib/always.h"
#include "W3DDevice/GameClient/W3DSmudge.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "W3DDevice/GameClient/R3DHeat.h"		// Ronin @feature 27/12/2026 DX9: the shimmer's drawing, through the pass layer
#include "W3DDevice/GameClient/R3DPass.h"
#include "Common/GameMemory.h"
#include "GameClient/View.h"
#include "WW3D2/rinfo.h"
#include "WW3D2/camera.h"


SmudgeManager *TheSmudgeManager=nullptr;

W3DSmudgeManager::W3DSmudgeManager()
{
}

W3DSmudgeManager::~W3DSmudgeManager()
{
	ReleaseResources();
}

void W3DSmudgeManager::init()
{
	SmudgeManager::init();
	ReAcquireResources();
}

void W3DSmudgeManager::reset()
{
	SmudgeManager::reset();	//base
}

void W3DSmudgeManager::ReleaseResources()
{
	R3DHeat::releaseResources();
}

void W3DSmudgeManager::ReAcquireResources()
{
	ReleaseResources();
	R3DHeat::acquireResources();
}


Bool W3DSmudgeManager::testHardwareSupport()
{
	if (m_hardwareSupportStatus == SMUDGE_SUPPORT_UNKNOWN)
	{
		if (W3DShaderManager::canRenderToTexture())
		{
			m_hardwareSupportStatus = SMUDGE_SUPPORT_YES;
			DEBUG_LOG(("W3DSmudge: Hardware support = YES (canRenderToTexture)"));
		}
		else
		{
			m_hardwareSupportStatus = SMUDGE_SUPPORT_NO;
			DEBUG_LOG(("W3DSmudge: Hardware support = NO"));
		}
	}

	return (SMUDGE_SUPPORT_YES == m_hardwareSupportStatus);
}

void W3DSmudgeManager::render(RenderInfoClass& rinfo)
{
	//Verify that the card supports the effect.
	if (!testHardwareSupport())
		return;

	// TheSuperHackers @performance stephanmeesters 14/08/2026 Early return when we have no smudge sets
	// or if the global smudge set is the only set and contains no smudges.
	if (m_usedSmudgeSetList.empty() || (m_usedSmudgeSetList.size() == 1 && m_usedSmudgeSetList.front()->getUsedSmudgeCount() == 0))
	{
		m_smudgeCountLastFrame = 0;
		return;
	}

	CameraClass& camera = rinfo.Camera;
	Vector3 vsVert;
	Vector4 ssVert;
	Real uvSpanX, uvSpanY;
	Vector3 vertex_offsets[4] = {
		Vector3(-0.5f, 0.5f, 0.0f),
		Vector3(-0.5f, -0.5f, 0.0f),
		Vector3(0.5f, -0.5f, 0.0f),
		Vector3(0.5f, 0.5f, 0.0f)
	};

	Matrix4x4 proj;
	Matrix3D view;

	camera.Get_View_Matrix(&view);
	camera.Get_Projection_Matrix(&proj);

	// Ronin @feature 27/12/2026 DX9: R3DHeat copies the frame at the draw; its size is what the uv are on.
	R3DPass::FrameInfo frame;
	if (!R3DPass::frameInfo(frame))
		return;

	Real texClampX = (Real)TheTacticalView->getWidth() / (Real)frame.width;
	Real texClampY = (Real)TheTacticalView->getHeight() / (Real)frame.height;

	Real texScaleX = texClampX * 0.5f;
	Real texScaleY = texClampY * 0.5f;

	SmudgeSetDeque::iterator setIt=m_usedSmudgeSetList.begin();	//first set that didn't fit into render batch.
	Int count = 0;

	for(; setIt != m_usedSmudgeSetList.end(); ++setIt)
	{
		SmudgeSet* set=*setIt;
		SmudgeDeque::iterator smudgeIt=set->getUsedSmudgeList().begin();

		for (; smudgeIt != set->getUsedSmudgeList().end(); ++smudgeIt)
		{
			Smudge* smudge=*smudgeIt;
			if (!smudge->m_draw)
				continue;

			//Get view-space center
			Matrix3D::Transform_Vector(view,smudge->m_pos,&vsVert);

			//Get 5 view-space vertices
			Smudge::smudgeVertex *verts=smudge->m_verts;

			//Do center vertex outside 'for' loop since it's different.				  
			verts[4].pos = vsVert;

			for (Int i = 0; i < 4; i++)
			{
				verts[i].pos = vsVert + vertex_offsets[i] * smudge->m_size;
				//Ge uv coordinates for each vertex
				ssVert = proj * verts[i].pos;
				Real oow = 1.0f / ssVert.W;
				ssVert *= oow; //returned in camera space which is -1,-1 (bottom-left) to 1,1 (top-right)
				verts[i].uv.Set((ssVert.X + 1.0f) * texScaleX, (1.0f - ssVert.Y) * texScaleY);

				Vector2& thisUV = verts[i].uv;

				// Zero coordinates that fall outside valid texel bounds
				if (thisUV.X > texClampX)
					smudge->m_offset.X = 0;
				else if (thisUV.X < 0)
					smudge->m_offset.X = 0;

				if (thisUV.Y > texClampY)
					smudge->m_offset.Y = 0;
				else if (thisUV.Y < 0)
					smudge->m_offset.Y = 0;
			}

			//Finish center vertex
			//Ge uv coordinates by interpolating corner uv coordinates and applying desired o																						  
			uvSpanX = verts[3].uv.X - verts[0].uv.X;
			uvSpanY = verts[1].uv.Y - verts[0].uv.Y;
			verts[4].uv.X = verts[0].uv.X + uvSpanX * (0.5f + smudge->m_offset.X);
			// @bugfix Ronin 04/03/2026 Was using m_offset.X for Y axis
			verts[4].uv.Y = verts[0].uv.Y + uvSpanY * (0.5f + smudge->m_offset.Y);

			count++;   //increment visible smudge count.
			
		}
	}

	R3DHeat::draw(m_usedSmudgeSetList, count, texClampX, texClampY);
}
