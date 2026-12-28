/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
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

// Ronin @feature 28/12/2026 DX12: the Direct3D 12 device: the card, the window's buffers, the frame, and a new start after the
// driver stopped. No engine headers here: a small test program runs this file alone.

#pragma once

#include <windows.h>

struct ID3D12Device;
struct ID3D12GraphicsCommandList;
struct ID3D12Resource;

namespace R3DDevice12
{
	typedef void (*LogFunction)(const char *text);
	// Ronin @feature 28/12/2026 DX12: TRUE before the lost device goes, FALSE once the new one stands: for all who own things on the card
	typedef void (*OwnerFunction)(bool lost);

	struct Settings
	{
		HWND			window;
		unsigned		width;			// the game's picture; the window may be another size, the last pass scales
		unsigned		height;
		bool			vsync;
		bool			checker;		// Direct3D's own error checker: slow, for tests
		LogFunction		log;			// may be nullptr
		OwnerFunction	owners;			// may be nullptr
	};

	// Ronin @feature 28/12/2026 DX12: the card the device would take, or in `text` why there is none
	bool	findCard(char *text, size_t size);

	bool	start(const Settings &settings);
	void	stop();
	bool	running();						// false while the device is lost, too
	unsigned	starts();					// how many devices there were; another number = everything on the card is gone

	bool	resize(unsigned width, unsigned height);
	void	setVSync(bool on);
	bool	vsync();
	// Ronin @feature 28/12/2026 DX12: DX8Wrapper::Set_Gamma's values, drawn by the last pass; 1, 0, 1 = the picture as it is
	void	setBrightness(float gamma, float bright, float contrast, bool useLimit);

	// Ronin @feature 28/12/2026 DX12: a frame: beginFrame waits for the card where it is behind and brings a lost device back.
	// FALSE = no device this time, draw nothing.
	bool	beginFrame();
	void	clear(bool color, const float rgba[4], bool depth, float z, bool stencil, unsigned value);
	void	endFrame();						// the last pass, then the window shows it
	bool	readFrame(void *bgra, unsigned pitch);	// the picture so far, rows from the top; waits for the card

	ID3D12Device				*device();
	ID3D12GraphicsCommandList	*list();		// open between start and stop, in a frame or not
	void	submit(bool wait);				// what the list holds goes to the card now; the list stays open
	void	releaseLater(IUnknown *object);		// once the card is done with the frames that may use it

	unsigned	checkerMessages();			// how many the error checker had since the start
}
