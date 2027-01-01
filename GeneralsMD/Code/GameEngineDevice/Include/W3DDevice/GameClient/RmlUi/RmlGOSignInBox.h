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

// Ronin @feature 22/11/2026 DX9: Generals Online's sign-in dialog (GOSignInDialog.wnd) drawn by RmlUi. GO's code runs
// unchanged: this hides its window, shows what it holds, and presses its buttons.
// Ronin @feature 01/01/2027 DX9: all its pages: the saved accounts, the browser and device sign-in, the connection, errors.
#pragma once

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

namespace Rml { class Context; class ElementDocument; class Event; }
class GameWindow;

class RmlGOSignInBox
{
public:
	static RmlGOSignInBox &instance();
	static void tick();		// RmlUiManager::update(): opens with GO's dialog window, follows it, closes when it goes
	// RmlUiManager::shutdown(): Rml::Shutdown() frees the document and context, and this outlives them.
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void open();
	void close();
	bool isVisible() const;
	void back();			// Escape: the dialog's Cancel (Back, OK) whenever it shows, as dialogInput()

private:
	RmlGOSignInBox() {}

	struct AccountModel
	{
		Rml::String name;
		Rml::String detail;			// last used, signs in at start, its own server
		bool confirm = false;		// its X was pressed once; the next press removes it
		int index = 0;				// GO's ButtonAccount<index> / ButtonRemoveAccount<index>
	};
	struct ChoiceModel
	{
		Rml::String label;
		bool on = false;
		int index = 0;				// the place in GO's combo box
	};

	void load();
	void read(GameWindow *root);
	void readAccounts(GameWindow *root);
	void readConnection(GameWindow *root);
	void readChoices(GameWindow *combo, Rml::Vector<ChoiceModel> &field, const char *name);
	void press(const char *buttonName);
	void choose(const char *comboName, const Rml::VariantList &args);
	void type(const char *entryName, Rml::String &field, Rml::Event &ev);

	void onPress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);		// any of GO's plain buttons, by its name
	void onAccount(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onRemoveAccount(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onServer(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onProxy(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onServerAddress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onProxyAddress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	GameWindow *m_root = nullptr;		// GO's dialog shown: a new one starts with no X pressed
	int m_confirmId = 0;				// GO's confirmRemoveId, which its file keeps to itself
	Rml::String m_firstNote;			// the connection page's note as it opened; another text there is an error

	struct Model
	{
		Rml::String title;
		Rml::String status;
		Rml::String message;
		bool busy = false;				// checking, waiting or signing in: the streak runs

		bool showAccounts = false;
		Rml::Vector<AccountModel> accounts;
		bool canAdd = false;
		Rml::String addLabel;

		bool showBrowser = false;
		Rml::String browserLabel;
		bool showDevice = false;
		Rml::String deviceLabel;
		bool showCode = false;
		Rml::String qrText;
		Rml::String deviceHint;
		Rml::String userCode;
		Rml::String address;
		Rml::String expiry;

		bool showConnectionPage = false;
		bool showServer = false;
		Rml::String serverLabel;
		Rml::Vector<ChoiceModel> servers;
		Rml::String serverAddress;
		bool serverCustom = false;
		Rml::String serverHint;
		Rml::String proxyLabel;
		Rml::Vector<ChoiceModel> proxies;
		Rml::String proxyAddress;
		bool proxyCustom = false;
		Rml::String proxyHint;
		Rml::String note;
		bool noteIsError = false;
		Rml::String testLabel;
		Rml::String saveLabel;

		bool showConnection = false;
		Rml::String connectionLabel;
		bool showAnother = false;
		Rml::String anotherLabel;
		bool showRetry = false;
		Rml::String retryLabel;
		bool showCancel = false;
		bool cancelIsOk = false;		// an error's lone OK goes where the answer goes, far right
		Rml::String cancelLabel;
	} m_model;
};

// Ronin @feature 01/01/2027 DX9: GO's connection test and proxy login (ProxyLogin.wnd), the same way. Its own document: GO also
// asks for a proxy's login without the sign-in dialog.
class RmlGOProxyBox
{
public:
	static RmlGOProxyBox &instance();
	static void tick();		// RmlUiManager::update(), as the sign-in box
	void releaseRml() { m_document = nullptr; m_modelHandle = Rml::DataModelHandle(); }

	void open();
	void close();
	bool isVisible() const;
	void back();			// Escape: the dialog's Cancel, as its dialogInput()

private:
	RmlGOProxyBox() {}

	void load();
	void read(GameWindow *root);
	void press(const char *buttonName);
	void type(const char *entryName, Rml::String &field, Rml::Event &ev);
	void check(const char *boxName, const char *variable, Rml::Event &ev);

	void onPress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);		// Ok, Save or Cancel, by its name
	void onWindows(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onRemember(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onUserName(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);
	void onPassword(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &);

	Rml::ElementDocument *m_document = nullptr;
	Rml::DataModelHandle m_modelHandle;
	GameWindow *m_root = nullptr;	// GO's dialog shown
	bool m_focus = false;			// GO just focused its form: the field to fill in takes the focus here, as its showForm() does

	struct Model
	{
		Rml::String title;
		Rml::String message;		// GO's line: connecting, the test's result, why a login was refused
		bool messageIsError = false;
		bool busy = false;			// it tests, or checks the login
		bool showForm = false;
		Rml::String proxyLabel;
		Rml::String proxy;
		Rml::String windowsLabel;
		Rml::String windowsTip;
		bool windowsOn = false;
		bool windowsEnabled = false;	// off where the proxy cannot use the Windows login
		bool typedEnabled = false;		// the name and password count: no Windows login, nothing being checked
		Rml::String userLabel;
		Rml::String userName;
		Rml::String userTip;
		Rml::String passwordLabel;
		Rml::String password;
		Rml::String passwordTip;
		Rml::String rememberLabel;
		Rml::String rememberTip;
		bool rememberOn = false;
		bool canOk = false;
		Rml::String okLabel;
		bool showSave = false;		// a failed test: Back, Cancel or save all the same
		Rml::String saveLabel;
		bool canCancel = false;
		Rml::String cancelLabel;
	} m_model;
};
