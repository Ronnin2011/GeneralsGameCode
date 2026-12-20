#pragma once

#include "Lib/BaseType.h"
#include "Common/AsciiString.h"
#include "Common/UnicodeString.h"

#include <string>
#include <vector>

class DisplayString;
class PSPlayerStats;
class Image;

// The mini profile of a player: the persona of the welcome screen, the name, the presence and the stats. The user
// section shows it for the local player and the hover card shows it for a player under the mouse in the online menus.

struct GenOnlineProfileLine
{
	UnicodeString label;
	UnicodeString value;
	// Signal bars drawn right of the value for a connection line, 1 to 5, or 0 and less for none.
	Int bars = 0;
	// A bright label reads like a value, for a list of names.
	Bool bright = FALSE;
	// A section line starts a group under a rule, with its label as the group title and no value.
	Bool section = FALSE;
	// A warning line shows its label across the card in the error colour.
	Bool warning = FALSE;
};

struct GenOnlinePlayerCardInfo
{
	int64_t user = -1;
	UnicodeString name;
	// A presence of the user section dots, or empty for a player whose presence is not known.
	std::string presence;
	UnicodeString activity;
	// Lines the menu adds below the stats, such as the connection of a game setup slot.
	std::vector<GenOnlineProfileLine> lines;
};

// Draws the persona in a square, the new player image while the stats are not known.
void GenOnlineDrawPersona(const PSPlayerStats *stats, Int x, Int y, Int size);

// Draws rating, monthly rating and win rate as three columns and returns the bottom of the row.
Int GenOnlineDrawProfileStats(const PSPlayerStats *stats, DisplayString *value, DisplayString *label, Int left, Int top, Int right);

// Draws a count as a value over a small label, centred in the cell, with "-" for a negative count that is not known.
void GenOnlineDrawCountStat(DisplayString *value, DisplayString *label, Int count, const UnicodeString &labelText, Int left, Int top, Int right, Int bottom);

// Shows the hover card of a player beside the screen rectangle under the mouse. The card waits a moment before it
// shows and hides once the mouse leaves the rectangle.
void GenOnlineShowPlayerCard(const GenOnlinePlayerCardInfo &info, Int left, Int top, Int right, Int bottom);
// Shows the hover card at once, for a click on the name of a player.
void GenOnlineShowPlayerCardNow(const GenOnlinePlayerCardInfo &info, Int left, Int top, Int right, Int bottom);
void GenOnlineHidePlayerCard();
// Shows the hover card of a lobby game in the same place and style as the card of a player: a title, a subtitle and lines.
// Shows the hover card of a map in the same place and style: its name, its players, its preview with the start positions and
// the supply and tech icons, and the icon counts. An empty map name lets a shown map card hide.
void GenOnlineShowMapCard(const AsciiString &mapName, Int left, Int top, Int right, Int bottom);
void GenOnlineShowGameCard(int64_t gameID, const UnicodeString &title, const UnicodeString &subtitle, const UnicodeString &detail, const Image *map,
	const std::vector<GenOnlineProfileLine> &lines, Int left, Int top, Int right, Int bottom);

// Draws the card of a player without a frame as the header of a player menu and returns its height, where a paint of FALSE only measures
// and the width is at least GenOnlinePlayerCardHeaderWidth().
Int GenOnlineDrawPlayerCardHeader(const GenOnlinePlayerCardInfo &info, Int left, Int top, Int width, Bool paint);
Int GenOnlinePlayerCardHeaderWidth();

// TRUE while the hover card is drawn, which starts once its show delay passed.
Bool GenOnlinePlayerCardShown();

// Ronin @feature 04/12/2026 DX9: the RmlUi card (RmlGOPlayerCard) draws the card in place of its window when the device
// registered one (ModernUI): what it shows, and each menu's info for a player row of its page drawn in RmlUi.
struct GenOnlinePlayerCardContent
{
	UnicodeString name;							// with the role prefix
	Int nameColor = 0;
	UnicodeString tag;
	std::string presence;						// a presence dot's status, empty for none
	UnicodeString second;						// the activity, or what the local player is to the player
	Int secondColor = 0;
	UnicodeString rank;							// with the relation when the activity took the second line
	std::string rankImage;						// mapped images: NewPlayer while the stats are not known
	std::string generalImage;
	UnicodeString statValues[3];
	UnicodeString statLabels[3];
	std::vector<GenOnlineProfileLine> lines;	// the stats' facts, or Loading...
	std::vector<GenOnlineProfileLine> extra;	// the menu's own lines
	GenOnlineProfileLine userID;				// GenID, empty unless the local player may inspect players
};

// The card last shown: FALSE while there is none, the mouse is outside its area or its delay has not passed.
Bool GenOnlinePlayerCardRead(GenOnlinePlayerCardContent &content);

class GameWindow;
Bool GenOnlineLobbyPlayerCardInfo(GameWindow *listbox, Int row, GenOnlinePlayerCardInfo &info);
// Ronin @feature 18/12/2026 DX9: a roster row's group heading, empty for a player row (GenOnlineLobbyMenu.cpp)
UnicodeString GenOnlineLobbyRosterHeading(Int row);
Bool GenOnlineCommunicatorPlayerCardInfo(int64_t user, GenOnlinePlayerCardInfo &info);
Bool GenOnlineGameSetupPlayerCardInfo(Int slotIndex, GenOnlinePlayerCardInfo &info);