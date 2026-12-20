#pragma once

#include <UI/Framework/EditorStyle.h>

#include <imgui/imgui.h>

#include <cstddef>
#include <string>
#include <vector>

class EnumNames;

namespace Rendering
{
	class TextureBuffer2DHandle;
}

// Small ImGui helpers shared by the editor's panels, so the same kinds of controls look and behave the same way
// everywhere
namespace Editor
{
	namespace EditorUI
	{
		// colour with its alpha replaced, packed for an ImDrawList
		ImU32 WithAlpha(const ImVec4& colour, float alpha);

		// A button in the accent colours, for a dialog's main action (Open, Save)
		bool PrimaryButton(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f));

		// ImGui::MenuItem, with its shortcut (e.g. "Ctrl+Z"; none if null or empty) ending at the menu's right edge,
		// inset as far as the labels are from its left. ImGui's own lines shortcuts up on their left instead.
		bool MenuItem(const char* label, const char* shortcut, bool enabled = true);

		// ImGui::TreeNodeEx, with its highlight's corners rounded like everything else's, and a selected node outlined in
		// the accent colour. ImGui always draws an unframed node's highlight square, so the editor's tree nodes use this
		// instead. It reads the node's row from ImGui's internals (LastItemData.DisplayRect, TablePushBackgroundChannel),
		// which an ImGui upgrade may change.
		bool TreeNode(const char* id, ImGuiTreeNodeFlags flags, const char* format, ...) IM_FMTARGS(3);

		// Text centred on centre, in the current font at fontSize
		void AddCentredText(ImDrawList* drawList, const ImVec2& centre, float fontSize, ImU32 colour, const char* text);

		// A vertical divider filling min..max, with rounded ends, in EditorStyle::k_dividerColour: a line between groups
		// in hand-drawn UI, such as the title bar's logo and its menus. Round min and max to whole pixels, or it blurs.
		void AddVerticalDivider(ImDrawList* drawList, const ImVec2& min, const ImVec2& max);

		// The ID ImGui draws texture by, for ImGui::Image, ImDrawList::AddImage and so on. The UI drawn this frame keeps
		// texture alive for as long as it's rendered, so draw textures only through this.
		ImTextureID TextureID(const Rendering::TextureBuffer2DHandle& texture);

		// A heading in EditorStyle::k_headingColour with a separator under it
		void SectionHeading(const char* text);

		// Shows text as a tooltip while the last item is hovered; does nothing for null or empty text
		void ItemTooltip(const char* text);

		// Small icons drawn with lines, since the editor's fonts only have Latin glyphs
		enum class EIcon
		{
			// A circular arrow: back to how it was
			Reset,
			// A cross: empty it
			Clear,
			// Chevrons pointing left, right and up: back, forward and up a level
			Back,
			Forward,
			Up,
			// A pin standing up: stays open. Lying on its side: hides itself when not in use.
			Pin,
			Unpin
		};

		// A square, frame-height button showing icon, with tooltip on hover; true on the frame it's clicked
		bool IconButton(const char* id, EIcon icon, const char* tooltip = nullptr);
		// The width an IconButton takes
		float GetIconButtonWidth();

		// Pictures of kinds of object, filled in their own colours with dark outlines, e.g. over a light or a camera in
		// the scene view. Unlike EIcon they aren't drawn on buttons.
		enum class EObjectIcon
		{
			// A directional light: a disc with eight rays
			Sun,
			// A point light: round glass over a screw base
			Bulb,
			// A camera: a movie camera's body with two film reels on top and its lens to the right
			Camera,
			// A reflection probe: a mirrored ball with a highlight
			ReflectionProbe
		};

		// Screen-space box around a drawn object icon, to click it by
		struct IconBounds
		{
			ImVec2 Min;
			ImVec2 Max;
		};

		// Draws icon around centre at its usual size (about 30 px across) times scale, with alpha scaling its opacity
		IconBounds DrawObjectIcon(ImDrawList& drawList, const ImVec2& centre, EObjectIcon icon, float alpha, float scale = 1.0f);

		// A radio button that selects option into value; true on the frame it's clicked
		template <typename T>
		bool RadioOption(const char* label, T& value, T option)
		{
			if (ImGui::RadioButton(label, value == option))
			{
				value = option;
				return true;
			}
			return false;
		}

		// How the editor shows a length in metres ("0.25 m") and an angle in degrees ("15°"), so options read the same in
		// every panel
		std::string FormatMetres(float metres);
		std::string FormatDegrees(float degrees);

		// A drop-down of labels, as wide as the settings pages' others, selecting an index into selected; true on the
		// frame one is picked. Closed, it shows the selected label, or unlisted when selected isn't one of them (e.g. a
		// rate Engine.ini set that the options don't list). id is ImGui's, e.g. "##MaxFrameRate".
		bool Combo(const char* id, const std::vector<std::string>& labels, size_t& selected, const char* unlisted = "");
		// The same with a value's name per option
		bool EnumCombo(const char* id, const EnumNames& names, size_t& selected);
		// The same for only the first count names, e.g. the qualities a method has
		bool EnumCombo(const char* id, const EnumNames& names, size_t count, size_t& selected);

		//
		// Toolbars (a panel's menu bar): controls in groups, with wide gaps between groups and tight spacing within
		//

		// Tight spacing between the controls in a group, for as long as it's in scope
		class ScopedToolbarSpacing
		{
		public:
			ScopedToolbarSpacing();
			~ScopedToolbarSpacing();

			ScopedToolbarSpacing(const ScopedToolbarSpacing&) = delete;
			ScopedToolbarSpacing& operator=(const ScopedToolbarSpacing&) = delete;
		};

		// A vertical separator with a gap either side, before a group of controls
		void ToolbarGroupSeparator();

		//
		// Property tables: a label column and a value column, as in the Object Inspector
		//

		// The label column's width for labels as wide as widestLabelWidth (from ImGui::CalcTextSize), capped so the
		// values keep at least half the space
		float CalcLabelColumnWidth(float widestLabelWidth);

		// A table column for figures, between ImGui::BeginTable and the first row: fixed as wide as the wider of header and
		// widestText (e.g. "000.00"), so figures that change don't move it or the columns after it
		void SetupFiguresColumn(const char* header, const char* widestText);
		// text against the right edge of the current table cell, so figures line up on their last digit; greyed out
		// (ImGuiCol_TextDisabled) for headers and units
		void TextAlignedRight(const char* text, bool isDisabled = false);

		// Pair with EndPropertyTable if it returns true
		bool BeginPropertyTable(const char* id, float labelColumnWidth);
		void EndPropertyTable();

		// Starts a row, draws its label in labelColour (shown in full on hover when it doesn't fit, or tooltip if
		// there is one) and moves to the value column, sized for a full-width widget
		void PropertyRow(const char* label, const char* tooltip = nullptr, const ImVec4& labelColour = EditorStyle::k_labelColour);

		// A row across both columns that starts a section of related rows: title, then a line to the row's end. An
		// empty title draws just the line, e.g. to end a section before rows that aren't in one.
		void PropertySectionRow(const char* title);

		// Lets what's drawn next in a property table's label column run across the row to its right edge, and down to
		// bottom, while keeping it inside the table's visible area. Pair with ImGui::PopClipRect.
		void PushPropertyRowClipRect(float bottom);

		// Starts a row whose content runs across both columns (e.g. an image) and returns its width. Pair with
		// EndPropertyWideRow.
		float BeginPropertyWideRow();
		void EndPropertyWideRow();
	}
}
