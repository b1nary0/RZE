#pragma once

#include <EngineCore/Resources/ResourceHandler.h>

#include <Windowing/TitleBarLayout.h>

class Window;

namespace Editor
{
	class VersionCheck;

	// What makes the main menu bar the window's title bar, in place of the OS's (Window::SetCustomTitleBar): the
	// logo, the version and whether it's the newest (VersionCheck) before the menus, then the window's title centred in what's left, and the minimize, maximize and close
	// buttons. Each UI frame it tells the window which parts of the bar move it and which take clicks.
	class TitleBar
	{
	public:
		TitleBar() = default;
		~TitleBar() = default;

	public:
		// While resources can be loaded and released
		void Initialize();
		void ShutDown();

		// First thing in the main menu bar. Shows versionCheck's status beside the version.
		void Begin(const Window& window, const VersionCheck& versionCheck);
		// A part of the bar, from left to right, that takes clicks itself, e.g. the menus
		void AddControl(float left, float right);
		// Last thing in the main menu bar: the title and the window's buttons, and the status icon's tooltip (a click on
		// it checks again). Then gives the window the bar's layout.
		void End(Window& window, VersionCheck& versionCheck);

	private:
		void DrawLogo(const Window& window, const VersionCheck& versionCheck);
		// The status icon, in m_versionIcon
		void DrawVersionIcon(const VersionCheck& versionCheck) const;
		// Its tooltip, and a click checks again. After the menus: an item before them would move them.
		void UpdateVersionIcon(VersionCheck& versionCheck);
		void DrawTitle(const Window& window, float right);
		// Minimize, maximize (restore while maximized) and close, at the bar's right end
		void DrawWindowButtons(Window& window);

	private:
		// RZE/logo.png
		ResourceHandle m_logo;
		// Built up through the frame
		TitleBarLayout m_layout;
		// Where the status icon is this frame, on screen; empty while it isn't shown
		float m_versionIconLeft = 0.0f;
		float m_versionIconTop = 0.0f;
		float m_versionIconSize = 0.0f;
	};
}
