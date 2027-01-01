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

// Ronin @feature 22/11/2026 DX9: GO's sign-in dialog in RmlUi. GenOnlineSignInDialog.cpp keeps building and driving its .wnd; this
// hides that window, shows its pages each frame, and sends its buttons' presses to the dialog's root.
#include "W3DDevice/GameClient/RmlUi/RmlGOSignInBox.h"

// GO's udp.h brings winsock.h and its NetworkMesh.h ws2ipdef.h, which needs winsock2.h first (as RmlOnlineWelcomeScreen.cpp).
#include <winsock2.h>
#include "GameNetwork/GenOnline/GenOnlineAccounts.h"
#include "GameNetwork/GenOnline/GenOnlineInterfaces.h"
#include "GameNetwork/GenOnline/GenOnlineQRCode.h"

#include "Common/NameKeyGenerator.h"
#include "Common/UnicodeString.h"
#include "Common/UnicodeUtf8.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetComboBox.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GadgetTextEntry.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/IMEManager.h"
#include "GameClient/RmlUiScreenRegistry.h"
#include "W3DDevice/GameClient/RmlUi/RmlUiManager.h"

#include <RmlUi/Core/ComputedValues.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/ElementInstancer.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/Factory.h>
#include <RmlUi/Core/Geometry.h>
#include <RmlUi/Core/Math.h>
#include <RmlUi/Core/Mesh.h>
#include <RmlUi/Core/MeshUtilities.h>
#include <RmlUi/Core/RenderManager.h>

#include <cstdio>
#include <cstring>
#include <ctime>

namespace
{
	// The registry's key: not a .wnd path, so GO's own winCreateLayout() of the dialog is never routed.
	const char *const kSignInBoxKey = "RmlUi/GOSignInBox";
	const char *const kRootName = "GOSignInDialog.wnd:GOSignInDialogRoot";
	const int kAccounts = (int)GenOnlineAccounts::MAX_ACCOUNTS;

	GameWindow *child(GameWindow *root, const char *name)
	{
		return TheWindowManager->winGetWindowFromId(root, TheNameKeyGenerator->nameToKey(AsciiString(name)));
	}

	bool shown(GameWindow *window)
	{
		return window != nullptr && !window->winIsHidden();
	}

	bool inside(GameWindow *window, GameWindow *root)
	{
		for (; window != nullptr; window = window->winGetParent())
			if (window == root)
				return true;
		return false;
	}

	Rml::String staticText(GameWindow *window)
	{
		return window != nullptr ? unicodeToUtf8(GadgetStaticTextGetText(window)) : Rml::String();
	}

	Rml::String label(GameWindow *button)
	{
		return button != nullptr ? unicodeToUtf8(button->winGetText()) : Rml::String();
	}

	Rml::String tooltip(GameWindow *window)
	{
		return window != nullptr ? unicodeToUtf8(window->winGetInstanceData()->getTooltipText()) : Rml::String();
	}

	bool custom(GameWindow *entry)
	{
		return shown(entry) && entry->winGetEnabled() != FALSE;	// GO's refreshConnection() enables it only for Custom
	}

	GenOnlineAuthInterface *auth()
	{
		return GenOnlineServicesManager::GetInterface<GenOnlineAuthInterface>();
	}

	template <typename T>
	void set(Rml::DataModelHandle &handle, const char *name, T &field, const T &value)
	{
		if (field == value)
			return;
		field = value;
		if (handle)
			handle.DirtyVariable(name);
	}

	// GenOnlineSignInDialog.cpp's drawAccountCard() line: last used, signs in at start, its own server.
	Rml::String accountDetail(const GenOnlineAccounts::SavedAccount &account, int defaultId)
	{
		Rml::String detail;
		// Ronin @feature 01/01/2027 GO: lastUsedText() counts the days by the calendar, so a sign-in late yesterday is not "today".
		const time_t used = (time_t)account.lastUsed;
		const time_t now = time(nullptr);
		tm usedLocal = {};
		tm nowLocal = {};
		const bool known = account.lastUsed > 0 && localtime_s(&usedLocal, &used) == 0 && localtime_s(&nowLocal, &now) == 0;
		const int days = known ? GenOnlineAccounts::CalendarDaysBetween(usedLocal, nowLocal) : -1;
		if (days == 0)
			detail = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOSignInLastUsedToday", L"Last used today"));
		else if (days == 1)
			detail = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOSignInLastUsedYesterday", L"Last used yesterday"));
		else if (days > 1)
			detail = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE_FORMAT("GUI:GOSignInLastUsedDays", L"Last used %d days ago", days));
		if (account.id == defaultId)
			detail += (detail.empty() ? "" : ", ") + unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOSignInDefaultAccount", L"signs in at start"));
		if (account.server.mode == "custom")
		{
			const size_t scheme = account.server.address.find("://");
			detail += (detail.empty() ? "" : ", ") + (scheme == std::string::npos ? account.server.address : account.server.address.substr(scheme + 3));
		}
		return detail;
	}

	// <qrcode text="..">: GO's drawQRCode() as an element. Every module is the same whole number of pixels, which a phone's
	// camera needs to read it, with the four light ones around that the format asks for.
	class RmlQRCodeElement : public Rml::Element
	{
	public:
		explicit RmlQRCodeElement(const Rml::String &tag) : Rml::Element(tag) {}

	protected:
		void OnRender() override
		{
			Rml::Element::OnRender();
			if (m_dirty)
				build();
			const Rml::Vector2f at = GetAbsoluteOffset(Rml::BoxArea::Content);
			if (m_geometry)
				m_geometry.Render(Rml::Vector2f(Rml::Math::Round(at.x), Rml::Math::Round(at.y)));
		}

		void OnResize() override
		{
			Rml::Element::OnResize();
			m_dirty = true;
		}

		void OnAttributeChange(const Rml::ElementAttributes &changed) override
		{
			Rml::Element::OnAttributeChange(changed);
			if (changed.find("text") != changed.end())
				m_dirty = true;
		}

	private:
		void build()
		{
			m_dirty = false;
			m_geometry = Rml::Geometry();
			const GenOnlineQRCode::Matrix qr = GenOnlineQRCode::Encode(GetAttribute<Rml::String>("text", ""));
			const Rml::Vector2f box = GetBox().GetSize(Rml::BoxArea::Content);
			const int total = qr.size + 2 * GenOnlineQRCode::QUIET_ZONE_MODULES;
			const int module = (int)(box.x < box.y ? box.x : box.y) / total;	// what is left over stays free, right and below
			if (qr.size == 0 || module < 1)
				return;
			const float side = (float)(module * total);
			const float quiet = (float)(module * GenOnlineQRCode::QUIET_ZONE_MODULES);
			const Rml::ColourbPremultiplied light(255, 255, 255, 255);
			const Rml::ColourbPremultiplied dark(0, 0, 0, 255);
			Rml::Mesh mesh;
			Rml::MeshUtilities::GenerateQuad(mesh, Rml::Vector2f(0.0f, 0.0f), Rml::Vector2f(side, side), light);
			for (int row = 0; row < qr.size; ++row)
			{
				for (int column = 0; column < qr.size; ++column)
				{
					if (!qr.IsDark(column, row))
						continue;
					const int first = column;
					while (qr.IsDark(column + 1, row))
						++column;
					Rml::MeshUtilities::GenerateQuad(mesh, Rml::Vector2f(quiet + first * module, quiet + row * module),
						Rml::Vector2f((float)((column + 1 - first) * module), (float)module), dark);
				}
			}
			m_geometry = GetRenderManager()->MakeGeometry(std::move(mesh));
		}

		Rml::Geometry m_geometry;
		bool m_dirty = true;
	};
}

//-------------------------------------------------------------------------------------------------
RmlGOSignInBox &RmlGOSignInBox::instance()
{
	static RmlGOSignInBox s_box;
	return s_box;
}

// GOSignInDialogOpen() makes the root; GOSignInDialogDestroy() takes it. Only with the RmlUi shell (ModernUI) up.
void RmlGOSignInBox::tick()
{
	RmlGOSignInBox &box = instance();
	GameWindow *root = nullptr;
	if (TheWindowManager != nullptr && RmlUiScreenRegistry::isRegistered(AsciiString("Menus/MainMenu.wnd")))
		root = child(nullptr, kRootName);

	if (root != box.m_root)
	{
		box.m_root = root;
		box.m_confirmId = 0;
	}
	if (root == nullptr)
	{
		if (box.isVisible())
			RmlUiScreenRegistry::close(AsciiString(kSignInBoxKey));
		return;
	}

	if (!box.isVisible())
		RmlUiScreenRegistry::open(AsciiString(kSignInBoxKey));
	if (!box.isVisible())
		return;	// no box (its document did not load): GO's own window stays up
	if (!root->winIsHidden())
		root->winHide(TRUE);	// its windows stay, unseen: GO's code still reads and writes them
	// The IME manager follows GO's focus and takes every WM_CHAR ahead of RmlUi's address fields.
	if (inside(TheWindowManager->winGetFocus(), root))
		TheWindowManager->winSetFocus(nullptr);
	if (TheIMEManager != nullptr && inside(TheIMEManager->getWindow(), root))
		TheIMEManager->attach(nullptr);
	box.read(root);
}

void RmlGOSignInBox::load()
{
	if (m_document || !TheRmlUiManager || !TheRmlUiManager->getContext())
		return;

	Rml::DataModelConstructor constructor = TheRmlUiManager->getContext()->CreateDataModel("signinbox");
	if (constructor)
	{
		if (Rml::StructHandle<AccountModel> account = constructor.RegisterStruct<AccountModel>())
		{
			account.RegisterMember("name", &AccountModel::name);
			account.RegisterMember("detail", &AccountModel::detail);
			account.RegisterMember("confirm", &AccountModel::confirm);
			account.RegisterMember("index", &AccountModel::index);
		}
		constructor.RegisterArray<Rml::Vector<AccountModel>>();
		if (Rml::StructHandle<ChoiceModel> choice = constructor.RegisterStruct<ChoiceModel>())
		{
			choice.RegisterMember("label", &ChoiceModel::label);
			choice.RegisterMember("on", &ChoiceModel::on);
			choice.RegisterMember("index", &ChoiceModel::index);
		}
		constructor.RegisterArray<Rml::Vector<ChoiceModel>>();
		constructor.Bind("title", &m_model.title);
		constructor.Bind("status", &m_model.status);
		constructor.Bind("message", &m_model.message);
		constructor.Bind("busy", &m_model.busy);
		constructor.Bind("show_accounts", &m_model.showAccounts);
		constructor.Bind("accounts", &m_model.accounts);
		constructor.Bind("can_add", &m_model.canAdd);
		constructor.Bind("add_label", &m_model.addLabel);
		constructor.Bind("show_browser", &m_model.showBrowser);
		constructor.Bind("browser_label", &m_model.browserLabel);
		constructor.Bind("show_device", &m_model.showDevice);
		constructor.Bind("device_label", &m_model.deviceLabel);
		constructor.Bind("show_code", &m_model.showCode);
		constructor.Bind("qr_text", &m_model.qrText);
		constructor.Bind("device_hint", &m_model.deviceHint);
		constructor.Bind("user_code", &m_model.userCode);
		constructor.Bind("address", &m_model.address);
		constructor.Bind("expiry", &m_model.expiry);
		constructor.Bind("show_connection_page", &m_model.showConnectionPage);
		constructor.Bind("show_server", &m_model.showServer);
		constructor.Bind("server_label", &m_model.serverLabel);
		constructor.Bind("servers", &m_model.servers);
		constructor.Bind("server_address", &m_model.serverAddress);
		constructor.Bind("server_custom", &m_model.serverCustom);
		constructor.Bind("server_hint", &m_model.serverHint);
		constructor.Bind("proxy_label", &m_model.proxyLabel);
		constructor.Bind("proxies", &m_model.proxies);
		constructor.Bind("proxy_address", &m_model.proxyAddress);
		constructor.Bind("proxy_custom", &m_model.proxyCustom);
		constructor.Bind("proxy_hint", &m_model.proxyHint);
		constructor.Bind("note", &m_model.note);
		constructor.Bind("note_is_error", &m_model.noteIsError);
		constructor.Bind("test_label", &m_model.testLabel);
		constructor.Bind("save_label", &m_model.saveLabel);
		constructor.Bind("show_connection", &m_model.showConnection);
		constructor.Bind("connection_label", &m_model.connectionLabel);
		constructor.Bind("show_another", &m_model.showAnother);
		constructor.Bind("another_label", &m_model.anotherLabel);
		constructor.Bind("show_retry", &m_model.showRetry);
		constructor.Bind("retry_label", &m_model.retryLabel);
		constructor.Bind("show_cancel", &m_model.showCancel);
		constructor.Bind("cancel_is_ok", &m_model.cancelIsOk);
		constructor.Bind("cancel_label", &m_model.cancelLabel);

		constructor.BindEventCallback("press", &RmlGOSignInBox::onPress, this);
		constructor.BindEventCallback("account", &RmlGOSignInBox::onAccount, this);
		constructor.BindEventCallback("remove_account", &RmlGOSignInBox::onRemoveAccount, this);
		constructor.BindEventCallback("server", &RmlGOSignInBox::onServer, this);
		constructor.BindEventCallback("proxy", &RmlGOSignInBox::onProxy, this);
		constructor.BindEventCallback("server_address_changed", &RmlGOSignInBox::onServerAddress, this);
		constructor.BindEventCallback("proxy_address_changed", &RmlGOSignInBox::onProxyAddress, this);
		m_modelHandle = constructor.GetModelHandle();
	}
	static Rml::ElementInstancerGeneric<RmlQRCodeElement> s_qrCodeInstancer;
	Rml::Factory::RegisterElementInstancer("qrcode", &s_qrCodeInstancer);
	m_document = TheRmlUiManager->loadScreen("Data/UI/SignInBox.rml");
}

void RmlGOSignInBox::open()
{
	load();
	if (!m_document)
		return;
	if (!m_document->IsVisible())
		m_document->Show(Rml::ModalFlag::Modal);
	m_document->PullToFront();
}

void RmlGOSignInBox::close()
{
	if (m_document && m_document->IsVisible())
		m_document->Hide();
}

bool RmlGOSignInBox::isVisible() const
{
	return m_document && m_document->IsVisible();
}

void RmlGOSignInBox::back()
{
	if (m_model.showCancel)
		press("GOSignInDialog.wnd:ButtonCancel");
}

// GO's showOnly() hides each page's controls but its own, so what shows tells the page; their texts are the box's.
void RmlGOSignInBox::read(GameWindow *root)
{
	GameWindow *message = child(root, "GOSignInDialog.wnd:StaticTextMessage");
	GameWindow *add = child(root, "GOSignInDialog.wnd:ButtonAddAccount");
	GameWindow *browser = child(root, "GOSignInDialog.wnd:ButtonSignInBrowser");
	GameWindow *device = child(root, "GOSignInDialog.wnd:ButtonSignInDevice");
	GameWindow *connection = child(root, "GOSignInDialog.wnd:ButtonConnection");
	GameWindow *another = child(root, "GOSignInDialog.wnd:ButtonUseAnotherAccount");
	GameWindow *retry = child(root, "GOSignInDialog.wnd:ButtonRetry");
	GameWindow *cancel = child(root, "GOSignInDialog.wnd:ButtonCancel");

	set(m_modelHandle, "title", m_model.title, staticText(child(root, "GOSignInDialog.wnd:StaticTextTitle")));
	set(m_modelHandle, "status", m_model.status, staticText(child(root, "GOSignInDialog.wnd:StaticTextSignInStatus")));
	set(m_modelHandle, "message", m_model.message, shown(message) ? staticText(message) : Rml::String());

	set(m_modelHandle, "show_accounts", m_model.showAccounts, shown(add));
	if (m_model.showAccounts)
	{
		set(m_modelHandle, "can_add", m_model.canAdd, add->winGetEnabled() != FALSE);
		set(m_modelHandle, "add_label", m_model.addLabel, label(add));
		readAccounts(root);
	}

	set(m_modelHandle, "show_browser", m_model.showBrowser, shown(browser));
	set(m_modelHandle, "browser_label", m_model.browserLabel, label(browser));
	set(m_modelHandle, "show_device", m_model.showDevice, shown(device));
	set(m_modelHandle, "device_label", m_model.deviceLabel, label(device));

	GenOnlineAuthInterface *signIn = auth();
	const bool showCode = shown(child(root, "GOSignInDialog.wnd:WindowQRCode")) && signIn != nullptr;
	set(m_modelHandle, "show_code", m_model.showCode, showCode);
	if (showCode)
	{
		set(m_modelHandle, "qr_text", m_model.qrText, Rml::String(signIn->GetDeviceCode().verificationUriComplete));
		set(m_modelHandle, "device_hint", m_model.deviceHint, staticText(child(root, "GOSignInDialog.wnd:StaticTextDeviceHint")));
		set(m_modelHandle, "user_code", m_model.userCode, staticText(child(root, "GOSignInDialog.wnd:StaticTextUserCode")));
		// GO's showDeviceExpiry(): the address, an empty line, how long the code is still good
		const Rml::String where = staticText(child(root, "GOSignInDialog.wnd:StaticTextVerificationUri"));
		const size_t gap = where.find("\n\n");
		set(m_modelHandle, "address", m_model.address, where.substr(0, gap));
		set(m_modelHandle, "expiry", m_model.expiry, gap == Rml::String::npos ? Rml::String() : where.substr(gap + 2));
	}

	readConnection(root);

	set(m_modelHandle, "show_connection", m_model.showConnection, shown(connection));
	set(m_modelHandle, "connection_label", m_model.connectionLabel, label(connection));
	set(m_modelHandle, "show_another", m_model.showAnother, shown(another));
	set(m_modelHandle, "another_label", m_model.anotherLabel, label(another));
	set(m_modelHandle, "show_retry", m_model.showRetry, shown(retry));
	set(m_modelHandle, "retry_label", m_model.retryLabel, label(retry));

	// An error's button says OK. Beside Retry it leaves the sign-in, as Cancel does on every other page, so it says that.
	Rml::String cancelLabel = label(cancel);
	const bool error = cancelLabel == unicodeToUtf8(TheGameText->fetch("GUI:Ok")) || cancelLabel == "OK";
	if (error && m_model.showRetry)
		cancelLabel = unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:Cancel", L"Cancel"));
	set(m_modelHandle, "show_cancel", m_model.showCancel, shown(cancel));
	set(m_modelHandle, "cancel_label", m_model.cancelLabel, cancelLabel);
	set(m_modelHandle, "cancel_is_ok", m_model.cancelIsOk, error && !m_model.showRetry);

	set(m_modelHandle, "busy", m_model.busy, !error && !m_model.showAccounts && !m_model.showConnectionPage);
}

// GO draws its cards itself, from the same list in the same order.
void RmlGOSignInBox::readAccounts(GameWindow *root)
{
	Rml::Vector<AccountModel> accounts;
	if (GenOnlineAuthInterface *signIn = auth())
	{
		const GenOnlineAccounts::AccountList &list = signIn->GetSavedAccounts();
		const std::vector<const GenOnlineAccounts::SavedAccount *> ordered = GenOnlineAccounts::Ordered(list);
		for (int i = 0; i < kAccounts && i < (int)ordered.size(); ++i)
		{
			char name[64];
			_snprintf_s(name, sizeof(name), _TRUNCATE, "GOSignInDialog.wnd:ButtonAccount%d", i);
			if (!shown(child(root, name)))
				continue;
			AccountModel account;
			account.name = !ordered[i]->displayName.empty() ? Rml::String(ordered[i]->displayName)
				: unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOSignInSavedAccount", L"Saved account"));
			account.confirm = ordered[i]->id == m_confirmId;
			account.detail = account.confirm
				? unicodeToUtf8(TheGameText->FETCH_OR_SUBSTITUTE("GUI:GOSignInConfirmRemove", L"Press X again to remove this account"))
				: accountDetail(*ordered[i], list.defaultId);
			account.index = i;
			accounts.push_back(account);
		}
	}
	bool same = accounts.size() == m_model.accounts.size();
	for (size_t i = 0; same && i < accounts.size(); ++i)
		same = accounts[i].name == m_model.accounts[i].name && accounts[i].detail == m_model.accounts[i].detail
			&& accounts[i].confirm == m_model.accounts[i].confirm && accounts[i].index == m_model.accounts[i].index;
	if (same)
		return;
	m_model.accounts.swap(accounts);
	if (m_modelHandle)
		m_modelHandle.DirtyVariable("accounts");
}

void RmlGOSignInBox::readConnection(GameWindow *root)
{
	GameWindow *save = child(root, "GOSignInDialog.wnd:ButtonSaveConnection");
	GameWindow *server = child(root, "GOSignInDialog.wnd:ComboBoxServer");
	GameWindow *serverAddress = child(root, "GOSignInDialog.wnd:TextEntryServerAddress");
	GameWindow *proxy = child(root, "GOSignInDialog.wnd:ComboBoxProxyMode");
	GameWindow *proxyAddress = child(root, "GOSignInDialog.wnd:TextEntryProxyAddress");
	const Rml::String note = staticText(child(root, "GOSignInDialog.wnd:StaticTextConnectionNote"));
	if (shown(save) && !m_model.showConnectionPage)
		m_firstNote = note;
	set(m_modelHandle, "show_connection_page", m_model.showConnectionPage, shown(save));
	if (!m_model.showConnectionPage)
		return;

	set(m_modelHandle, "show_server", m_model.showServer, shown(server));
	set(m_modelHandle, "server_label", m_model.serverLabel, staticText(child(root, "GOSignInDialog.wnd:StaticTextServer")));
	readChoices(server, m_model.servers, "servers");
	set(m_modelHandle, "server_custom", m_model.serverCustom, custom(serverAddress));
	set(m_modelHandle, "server_address", m_model.serverAddress, serverAddress ? unicodeToUtf8(GadgetTextEntryGetText(serverAddress)) : Rml::String());
	set(m_modelHandle, "server_hint", m_model.serverHint, tooltip(m_model.serverCustom ? serverAddress : server));

	set(m_modelHandle, "proxy_label", m_model.proxyLabel, staticText(child(root, "GOSignInDialog.wnd:StaticTextProxyMode")));
	readChoices(proxy, m_model.proxies, "proxies");
	set(m_modelHandle, "proxy_custom", m_model.proxyCustom, custom(proxyAddress));
	set(m_modelHandle, "proxy_address", m_model.proxyAddress, proxyAddress ? unicodeToUtf8(GadgetTextEntryGetText(proxyAddress)) : Rml::String());
	set(m_modelHandle, "proxy_hint", m_model.proxyHint, tooltip(m_model.proxyCustom ? proxyAddress : proxy));

	set(m_modelHandle, "note", m_model.note, note);
	set(m_modelHandle, "note_is_error", m_model.noteIsError, note != m_firstNote);
	set(m_modelHandle, "test_label", m_model.testLabel, label(child(root, "GOSignInDialog.wnd:ButtonTestConnection")));
	set(m_modelHandle, "save_label", m_model.saveLabel, label(save));
}

void RmlGOSignInBox::readChoices(GameWindow *combo, Rml::Vector<ChoiceModel> &field, const char *name)
{
	Rml::Vector<ChoiceModel> choices;
	GameWindow *list = combo != nullptr ? GadgetComboBoxGetListBox(combo) : nullptr;
	if (list != nullptr)
	{
		Int selected = -1;
		GadgetComboBoxGetSelectedPos(combo, &selected);
		const Int count = GadgetComboBoxGetLength(combo);
		for (Int i = 0; i < count; ++i)
		{
			ChoiceModel choice;
			choice.label = unicodeToUtf8(GadgetListBoxGetText(list, i, 0));
			choice.on = i == selected;
			choice.index = i;
			choices.push_back(choice);
		}
	}
	bool same = choices.size() == field.size();
	for (size_t i = 0; same && i < choices.size(); ++i)
		same = choices[i].label == field[i].label && choices[i].on == field[i].on;
	if (same)
		return;
	field.swap(choices);
	if (m_modelHandle)
		m_modelHandle.DirtyVariable(name);
}

// The press the .wnd's button would have made: GBM_SELECTED to the root's dialogSystem(). It may close the dialog.
void RmlGOSignInBox::press(const char *buttonName)
{
	GameWindow *root = TheWindowManager ? child(nullptr, kRootName) : nullptr;
	GameWindow *button = root ? child(root, buttonName) : nullptr;
	if (!shown(button) || button->winGetEnabled() == FALSE)
		return;
	TheWindowManager->winSendSystemMsg(root, GBM_SELECTED, (WindowMsgData)button, button->winGetWindowId());
}

// A pick in GO's combo box tells its root (GCM_SELECTED), whose refreshConnection() fills and opens the address entries.
void RmlGOSignInBox::choose(const char *comboName, const Rml::VariantList &args)
{
	GameWindow *root = TheWindowManager ? child(nullptr, kRootName) : nullptr;
	GameWindow *combo = root ? child(root, comboName) : nullptr;
	const int index = args.empty() ? -1 : args[0].Get<int>();
	if (!shown(combo) || index < 0 || index >= GadgetComboBoxGetLength(combo))
		return;
	Int selected = -1;
	GadgetComboBoxGetSelectedPos(combo, &selected);
	if (selected != index)
		GadgetComboBoxSetSelectedPos(combo, index);
}

// Each change of a custom address goes into GO's entry, which its readConnection() reads.
void RmlGOSignInBox::type(const char *entryName, Rml::String &field, Rml::Event &ev)
{
	GameWindow *root = TheWindowManager ? child(nullptr, kRootName) : nullptr;
	GameWindow *entry = root ? child(root, entryName) : nullptr;
	if (!custom(entry))
		return;
	field = ev.GetParameter<Rml::String>("value", field);
	GadgetTextEntrySetText(entry, utf8ToUnicode(field));
}

void RmlGOSignInBox::onPress(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	const Rml::String name = args.empty() ? Rml::String() : args[0].Get<Rml::String>();
	if (name == "AddAccount" && m_model.canAdd)
		m_confirmId = 0;	// as pressed() does; Connection and back keeps it
	press(("GOSignInDialog.wnd:Button" + name).c_str());
}

void RmlGOSignInBox::onAccount(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	const int index = args.empty() ? -1 : args[0].Get<int>();
	if (index < 0 || index >= kAccounts)
		return;
	m_confirmId = 0;
	press(("GOSignInDialog.wnd:ButtonAccount" + std::to_string(index)).c_str());
}

// GO's pressRemove(): the first press asks, the second removes.
void RmlGOSignInBox::onRemoveAccount(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	const int index = args.empty() ? -1 : args[0].Get<int>();
	GenOnlineAuthInterface *signIn = auth();
	if (index < 0 || index >= kAccounts || signIn == nullptr)
		return;
	const std::vector<const GenOnlineAccounts::SavedAccount *> ordered = GenOnlineAccounts::Ordered(signIn->GetSavedAccounts());
	if (index >= (int)ordered.size())
		return;
	const int id = ordered[index]->id;
	m_confirmId = m_confirmId == id ? 0 : id;
	press(("GOSignInDialog.wnd:ButtonRemoveAccount" + std::to_string(index)).c_str());
}

void RmlGOSignInBox::onServer(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	choose("GOSignInDialog.wnd:ComboBoxServer", args);
}

void RmlGOSignInBox::onProxy(Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args)
{
	choose("GOSignInDialog.wnd:ComboBoxProxyMode", args);
}

void RmlGOSignInBox::onServerAddress(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	type("GOSignInDialog.wnd:TextEntryServerAddress", m_model.serverAddress, ev);
}

void RmlGOSignInBox::onProxyAddress(Rml::DataModelHandle, Rml::Event &ev, const Rml::VariantList &)
{
	type("GOSignInDialog.wnd:TextEntryProxyAddress", m_model.proxyAddress, ev);
}
