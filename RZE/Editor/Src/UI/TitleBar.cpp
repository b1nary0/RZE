#include <UI/TitleBar.h>

#include <UI/Framework/EditorStyle.h>
#include <UI/Framework/EditorUI.h>

#include <Services/VersionCheck.h>

#include <RZE.h>

#include <EngineCore/Version.h>

#include <Graphics/Texture2D.h>

#include <Utils/Math/Math.h>
#include <Utils/Platform/Filepath.h>

#include <Windowing/Window.h>

#include <imgui/imgui.h>

#include <algorithm>
#include <cmath>

namespace
{
	// The logo's height at 96 DPI. logo.png is twice this, so it's sharp up to 200% scaling: ImGui only samples a
	// texture's top mip, and a 2:1 bilinear minification still averages every pixel.
	constexpr float k_logoHeight = 24.0f;
	// logo.png's letters end this many of its pixels from its left edge. Past them it has a divider, which the bar
	// doesn't draw from the image: it draws its own (EditorUI::AddVerticalDivider), after the version.
	constexpr float k_logoLettersWidth = 108.0f;
	// Space between the letters and the version, as a fraction of the logo's height
	constexpr float k_versionGap = 0.25f;
	// Space between the version and its status icon, as a fraction of the logo's height
	constexpr float k_versionIconGap = 0.25f;
	// The status icon's spinner, while a check runs: turns a second, and an arc this much of a circle
	constexpr float k_spinnerTurnsPerSecond = 1.0f;
	constexpr float k_spinnerArc = 0.75f;
	// Space either side of the divider, as a fraction of the logo's height: as logo.png has it
	constexpr float k_dividerGap = 1.0f / 3.0f;
	// The divider's height and thickness, as fractions of the logo's height: as logo.png has it (34 and 4 of 48)
	constexpr float k_dividerHeight = 34.0f / 48.0f;
	constexpr float k_dividerThickness = 4.0f / 48.0f;
	// Windows' caption buttons are 46 pixels wide at 96 DPI
	constexpr float k_buttonWidth = 46.0f;
	// Half the width of a button's glyph, at 96 DPI
	constexpr float k_glyphHalfSize = 5.0f;
	// Space kept around the title, at 96 DPI
	constexpr float k_titleMargin = 16.0f;

	const ImU32 k_buttonHovered = IM_COL32(255, 255, 255, 26);
	const ImU32 k_buttonPressed = IM_COL32(255, 255, 255, 46);
	// Windows' own close button colours
	const ImU32 k_closeHovered = IM_COL32(196, 43, 28, 255);
	const ImU32 k_closePressed = IM_COL32(200, 64, 49, 255);

	enum class EWindowButton
	{
		Minimize,
		Maximize,
		Restore,
		Close
	};

	// The bar's rect on screen
	ImVec2 GetBarMin()
	{
		return ImGui::GetWindowPos();
	}

	ImVec2 GetBarMax()
	{
		return ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowWidth(), ImGui::GetWindowPos().y + ImGui::GetWindowHeight());
	}

	// From screen to the window's client pixels, which is where the window's hit test looks
	Display::ScreenRect ToClientRect(const ImVec2& min, const ImVec2& max)
	{
		const ImVec2 origin = ImGui::GetMainViewport()->Pos;
		Display::ScreenRect rect;
		rect.Left = static_cast<int>(std::floor(min.x - origin.x));
		rect.Top = static_cast<int>(std::floor(min.y - origin.y));
		rect.Right = static_cast<int>(std::ceil(max.x - origin.x));
		rect.Bottom = static_cast<int>(std::ceil(max.y - origin.y));
		return rect;
	}

	void DrawGlyph(ImDrawList* drawList, EWindowButton button, const ImVec2& centre, float halfSize, float thickness, ImU32 colour)
	{
		// On pixel centres, so 1-pixel lines are crisp
		const ImVec2 c(std::floor(centre.x) + 0.5f, std::floor(centre.y) + 0.5f);
		const float s = std::floor(halfSize);
		switch (button)
		{
		case EWindowButton::Minimize:
			drawList->AddLine(ImVec2(c.x - s, c.y), ImVec2(c.x + s + 1.0f, c.y), colour, thickness);
			break;

		case EWindowButton::Maximize:
			drawList->AddRect(ImVec2(c.x - s, c.y - s), ImVec2(c.x + s, c.y + s), colour, 0.0f, 0, thickness);
			break;

		case EWindowButton::Restore:
		{
			// A window in front of another, offset up and to the right
			const float offset = std::floor(s * 0.4f);
			drawList->AddRect(ImVec2(c.x - s, c.y - s + offset), ImVec2(c.x + s - offset, c.y + s), colour, 0.0f, 0, thickness);
			drawList->AddLine(ImVec2(c.x - s + offset, c.y - s), ImVec2(c.x + s, c.y - s), colour, thickness);
			drawList->AddLine(ImVec2(c.x + s, c.y - s), ImVec2(c.x + s, c.y + s - offset), colour, thickness);
			break;
		}

		case EWindowButton::Close:
			drawList->AddLine(ImVec2(c.x - s, c.y - s), ImVec2(c.x + s, c.y + s), colour, thickness);
			drawList->AddLine(ImVec2(c.x + s, c.y - s), ImVec2(c.x - s, c.y + s), colour, thickness);
			break;
		}
	}

	// Lines on the version icon, for a circle of radius
	float GetIconLineThickness(float radius)
	{
		return std::max(1.5f, radius * 0.22f);
	}

	// A white check on a green circle
	void DrawUpToDateIcon(ImDrawList* drawList, const ImVec2& centre, float radius)
	{
		drawList->AddCircleFilled(centre, radius, ImGui::GetColorU32(Editor::EditorStyle::k_upToDateIconColour));
		const ImVec2 points[] = {
			ImVec2(centre.x - radius * 0.45f, centre.y + radius * 0.02f),
			ImVec2(centre.x - radius * 0.12f, centre.y + radius * 0.34f),
			ImVec2(centre.x + radius * 0.46f, centre.y - radius * 0.30f)
		};
		drawList->AddPolyline(points, 3, ImGui::GetColorU32(Editor::EditorStyle::k_iconGlyphLightColour), ImDrawFlags_None, GetIconLineThickness(radius));
	}

	// A white up arrow on an orange circle
	void DrawUpdateAvailableIcon(ImDrawList* drawList, const ImVec2& centre, float radius)
	{
		drawList->AddCircleFilled(centre, radius, ImGui::GetColorU32(Editor::EditorStyle::k_updateAvailableIconColour));
		const ImU32 glyph = ImGui::GetColorU32(Editor::EditorStyle::k_iconGlyphLightColour);
		const float thickness = GetIconLineThickness(radius);
		const ImVec2 tip(centre.x, centre.y - radius * 0.50f);
		drawList->AddLine(ImVec2(centre.x, centre.y + radius * 0.52f), ImVec2(centre.x, tip.y + thickness * 0.5f), glyph, thickness);
		const ImVec2 head[] = {
			ImVec2(centre.x - radius * 0.40f, centre.y - radius * 0.08f),
			tip,
			ImVec2(centre.x + radius * 0.40f, centre.y - radius * 0.08f)
		};
		drawList->AddPolyline(head, 3, glyph, ImDrawFlags_None, thickness);
	}

	// A dark "!" on a yellow triangle, as wide as the circles
	void DrawCheckFailedIcon(ImDrawList* drawList, const ImVec2& centre, float radius)
	{
		// Equilateral, and a little lower than centred, so it looks centred
		const float height = radius * 1.732f;
		const float top = centre.y - height * 0.55f;
		const float bottom = top + height;
		drawList->AddTriangleFilled(ImVec2(centre.x, top), ImVec2(centre.x + radius, bottom), ImVec2(centre.x - radius, bottom),
			ImGui::GetColorU32(Editor::EditorStyle::k_checkFailedIconColour));

		const ImU32 glyph = ImGui::GetColorU32(Editor::EditorStyle::k_iconGlyphDarkColour);
		const float thickness = GetIconLineThickness(radius);
		drawList->AddLine(ImVec2(centre.x, top + height * 0.36f), ImVec2(centre.x, top + height * 0.70f), glyph, thickness);
		drawList->AddCircleFilled(ImVec2(centre.x, top + height * 0.84f), thickness * 0.6f, glyph);
	}

	// A turning arc, while a check runs
	void DrawCheckingIcon(ImDrawList* drawList, const ImVec2& centre, float radius)
	{
		const float start = static_cast<float>(ImGui::GetTime()) * k_spinnerTurnsPerSecond * 2.0f * MathUtils::Pi;
		drawList->PathArcTo(centre, radius * 0.8f, start, start + k_spinnerArc * 2.0f * MathUtils::Pi);
		drawList->PathStroke(ImGui::GetColorU32(ImGuiCol_TextDisabled), ImDrawFlags_None, GetIconLineThickness(radius));
	}

	// "Couldn't check: <reason>", the local version's line, and so on: a line each
	std::string GetVersionTooltip(const Editor::VersionCheck& versionCheck)
	{
		const Editor::VersionReport& report = versionCheck.GetReport();
		const std::string localLine = Version::ToDisplayString(report.Local) + " is in this checkout: rebuild to run it";
		std::string text;
		switch (versionCheck.GetStatus())
		{
		case Editor::EVersionStatus::NotChecked:
		case Editor::EVersionStatus::Unavailable:
			return std::string();

		case Editor::EVersionStatus::Checking:
			return "Looking for a newer version...";

		case Editor::EVersionStatus::UpToDate:
			text = "Up to date: " + Version::GetDisplayString() + " (" + report.UpstreamName + ")";
			break;

		case Editor::EVersionStatus::UpdateAvailable:
			if (versionCheck.IsUpstreamNewer())
			{
				text = Version::ToDisplayString(report.Upstream) + " is on " + report.UpstreamName + "\n";
			}

			if (versionCheck.IsLocalNewer())
			{
				text += localLine + "\n";
			}

			text += "Running " + Version::GetDisplayString();
			break;

		case Editor::EVersionStatus::CheckFailed:
			text = "Couldn't look for a newer version: " + report.FailureReason;
			if (versionCheck.IsLocalNewer())
			{
				text += "\n" + localLine;
			}
			break;
		}
		return text + "\nClick to check again";
	}

	// A button the bar's height, with its glyph drawn in the middle. True when it's clicked.
	bool WindowButton(const char* id, EWindowButton button, const ImVec2& min, const ImVec2& max, float dpiScale, bool isWindowFocused)
	{
		ImGui::SetCursorScreenPos(min);
		const bool isClicked = ImGui::InvisibleButton(id, ImVec2(max.x - min.x, max.y - min.y));
		const bool isHovered = ImGui::IsItemHovered();
		const bool isPressed = ImGui::IsItemActive();

		ImDrawList* const drawList = ImGui::GetWindowDrawList();
		const bool isClose = button == EWindowButton::Close;
		if (isPressed || isHovered)
		{
			const ImU32 background = isClose ? (isPressed ? k_closePressed : k_closeHovered) : (isPressed ? k_buttonPressed : k_buttonHovered);
			drawList->AddRectFilled(min, max, background);
		}

		const ImU32 colour = (isClose && isHovered) || isWindowFocused
			? ImGui::GetColorU32(ImGuiCol_Text)
			: ImGui::GetColorU32(ImGuiCol_TextDisabled);
		const ImVec2 centre((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
		DrawGlyph(drawList, button, centre, k_glyphHalfSize * dpiScale, std::max(1.0f, std::floor(dpiScale)), colour);
		return isClicked;
	}
}

namespace Editor
{
	void TitleBar::Initialize()
	{
		m_logo = RZE().GetResourceHandler().LoadResource<Texture2D>(Filepath("logo.png"));
	}

	void TitleBar::ShutDown()
	{
		m_logo = ResourceHandle::EmptyHandle();
	}

	void TitleBar::Begin(const Window& window, const VersionCheck& versionCheck)
	{
		m_layout = TitleBarLayout();
		m_versionIconSize = 0.0f;
		DrawLogo(window, versionCheck);
	}

	void TitleBar::AddControl(float left, float right)
	{
		m_layout.Controls.push_back(ToClientRect(ImVec2(left, GetBarMin().y), ImVec2(right, GetBarMax().y)));
	}

	void TitleBar::End(Window& window, VersionCheck& versionCheck)
	{
		const float buttonsLeft = GetBarMax().x - 3.0f * std::round(k_buttonWidth * window.GetDpiScale());
		DrawTitle(window, buttonsLeft);
		DrawWindowButtons(window);
		// After the title, which starts where the menus left the cursor
		UpdateVersionIcon(versionCheck);

		m_layout.Height = ToClientRect(GetBarMin(), GetBarMax()).Bottom;
		// Clicks on the bar close an open menu, rather than moving the window with the menu left open
		if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
		{
			m_layout.Controls.push_back(ToClientRect(GetBarMin(), GetBarMax()));
		}
		window.SetTitleBarLayout(std::move(m_layout));
	}

	void TitleBar::DrawLogo(const Window& window, const VersionCheck& versionCheck)
	{
		const Texture2D* const logo = m_logo.IsValid() ? RZE().GetResourceHandler().GetResource<Texture2D>(m_logo) : nullptr;
		if (logo == nullptr || !logo->IsOnGPU())
		{
			return;
		}

		const ImVec2 barMin = GetBarMin();
		const float barHeight = GetBarMax().y - barMin.y;
		const Vector2D dimensions = logo->GetDimensions();
		const float height = std::min(barHeight, std::round(k_logoHeight * window.GetDpiScale()));

		// As far from the bar's left edge as from its top. Only the letters part of the image.
		const float margin = std::round((barHeight - height) * 0.5f);
		const ImVec2 min(barMin.x + margin, barMin.y + margin);
		const float lettersWidth = std::round(height * k_logoLettersWidth / dimensions.Y());
		ImDrawList* const drawList = ImGui::GetWindowDrawList();
		drawList->AddImage(EditorUI::TextureID(logo->GetPlatformObject()), min, ImVec2(min.x + lettersWidth, min.y + height),
			ImVec2(0.0f, 0.0f), ImVec2(k_logoLettersWidth / dimensions.X(), 1.0f));

		// The version, dimmed, its status icon (none before a check, or with nothing to check against), then the divider
		const std::string& version = Version::GetDisplayString();
		const ImVec2 versionSize = ImGui::CalcTextSize(version.c_str());
		const float versionLeft = min.x + lettersWidth + std::round(height * k_versionGap);
		const float barCentreY = std::round(barMin.y + barHeight * 0.5f);
		drawList->AddText(ImVec2(versionLeft, barCentreY - std::round(versionSize.y * 0.5f)), ImGui::GetColorU32(ImGuiCol_TextDisabled), version.c_str());

		float versionRight = versionLeft + versionSize.x;
		const EVersionStatus versionStatus = versionCheck.GetStatus();
		if (versionStatus != EVersionStatus::NotChecked && versionStatus != EVersionStatus::Unavailable)
		{
			m_versionIconSize = std::round(ImGui::GetFontSize());
			m_versionIconLeft = std::round(versionRight + height * k_versionIconGap);
			m_versionIconTop = std::round(barCentreY - m_versionIconSize * 0.5f);
			DrawVersionIcon(versionCheck);
			versionRight = m_versionIconLeft + m_versionIconSize;
		}

		const float dividerThickness = std::max(1.0f, std::round(height * k_dividerThickness));
		const float dividerLeft = std::round(versionRight + height * k_dividerGap);
		const float dividerHalfHeight = std::round(height * k_dividerHeight * 0.5f);
		EditorUI::AddVerticalDivider(drawList, ImVec2(dividerLeft, barCentreY - dividerHalfHeight), ImVec2(dividerLeft + dividerThickness, barCentreY + dividerHalfHeight));

		// Moves the menus along past it. A menu in the bar puts its label half the item spacing past the cursor.
		const float menusLeft = dividerLeft + dividerThickness + std::round(height * k_dividerGap) - std::floor(ImGui::GetStyle().ItemSpacing.x * 0.5f);
		ImGui::SetCursorScreenPos(ImVec2(menusLeft, ImGui::GetCursorScreenPos().y));
	}

	void TitleBar::DrawVersionIcon(const VersionCheck& versionCheck) const
	{
		const float radius = m_versionIconSize * 0.5f;
		const ImVec2 centre(m_versionIconLeft + radius, m_versionIconTop + radius);
		ImDrawList* const drawList = ImGui::GetWindowDrawList();
		switch (versionCheck.GetStatus())
		{
		case EVersionStatus::NotChecked:
		case EVersionStatus::Unavailable:
			break;
		case EVersionStatus::Checking:
			DrawCheckingIcon(drawList, centre, radius);
			break;
		case EVersionStatus::UpToDate:
			DrawUpToDateIcon(drawList, centre, radius);
			break;
		case EVersionStatus::UpdateAvailable:
			DrawUpdateAvailableIcon(drawList, centre, radius);
			break;
		case EVersionStatus::CheckFailed:
			DrawCheckFailedIcon(drawList, centre, radius);
			break;
		}
	}

	void TitleBar::UpdateVersionIcon(VersionCheck& versionCheck)
	{
		if (m_versionIconSize <= 0.0f)
		{
			return;
		}

		const ImVec2 min(m_versionIconLeft, m_versionIconTop);
		const ImVec2 max(m_versionIconLeft + m_versionIconSize, m_versionIconTop + m_versionIconSize);
		ImGui::SetCursorScreenPos(min);
		const bool isClicked = ImGui::InvisibleButton("##VersionStatus", ImVec2(m_versionIconSize, m_versionIconSize));
		m_layout.Controls.push_back(ToClientRect(min, max));

		if (ImGui::IsItemHovered())
		{
			ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
			ImGui::SetTooltip("%s", GetVersionTooltip(versionCheck).c_str());
		}

		if (isClicked)
		{
			versionCheck.Start();
		}
	}

	void TitleBar::DrawTitle(const Window& window, float right)
	{
		const std::string& title = window.GetTitle();
		const float margin = k_titleMargin * window.GetDpiScale();
		const float left = ImGui::GetCursorScreenPos().x + margin;
		right -= margin;
		if (title.empty() || right <= left)
		{
			return;
		}

		// Centred on the bar, unless that would run into what's beside it
		const ImVec2 barMin = GetBarMin();
		const ImVec2 barMax = GetBarMax();
		const ImVec2 size = ImGui::CalcTextSize(title.c_str());
		float x = (barMin.x + barMax.x - size.x) * 0.5f;
		x = std::max(left, std::min(x, right - size.x));
		const ImVec2 position(std::round(x), std::round((barMin.y + barMax.y - size.y) * 0.5f));

		const ImVec4 clip(left, barMin.y, right, barMax.y);
		const ImU32 colour = ImGui::GetColorU32(window.IsFocused() ? ImGuiCol_Text : ImGuiCol_TextDisabled);
		ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), position, colour, title.c_str(), nullptr, 0.0f, &clip);
	}

	void TitleBar::DrawWindowButtons(Window& window)
	{
		const float dpiScale = window.GetDpiScale();
		const float width = std::round(k_buttonWidth * dpiScale);
		const ImVec2 barMax = GetBarMax();
		const float top = GetBarMin().y;
		const bool isFocused = window.IsFocused();
		const bool isMaximized = window.IsMaximised();

		const ImVec2 minimizeMin(barMax.x - 3.0f * width, top);
		const ImVec2 maximizeMin(barMax.x - 2.0f * width, top);
		const ImVec2 closeMin(barMax.x - width, top);

		if (WindowButton("##Minimize", EWindowButton::Minimize, minimizeMin, ImVec2(maximizeMin.x, barMax.y), dpiScale, isFocused))
		{
			window.Minimize();
		}
		if (WindowButton("##Maximize", isMaximized ? EWindowButton::Restore : EWindowButton::Maximize, maximizeMin, ImVec2(closeMin.x, barMax.y), dpiScale, isFocused))
		{
			if (isMaximized)
			{
				window.Restore();
			}
			else
			{
				window.Maximize();
			}
		}
		if (WindowButton("##Close", EWindowButton::Close, closeMin, barMax, dpiScale, isFocused))
		{
			window.RequestClose();
		}

		m_layout.Controls.push_back(ToClientRect(minimizeMin, ImVec2(maximizeMin.x, barMax.y)));
		m_layout.Controls.push_back(ToClientRect(closeMin, barMax));
		m_layout.MaximizeButton = ToClientRect(maximizeMin, ImVec2(closeMin.x, barMax.y));
	}
}
