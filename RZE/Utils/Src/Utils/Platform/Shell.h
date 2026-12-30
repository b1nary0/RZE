#pragma once

class Filepath;

// What the desktop does with files, behind one interface so callers don't need the OS's headers
namespace Shell
{
	// Opens the OS's file browser (Explorer on Windows) on a folder, or on a file's folder with the file selected.
	// False if it couldn't be opened, e.g. the path doesn't exist.
	bool ShowInFileBrowser(const Filepath& path);

	// Whether the Recycle Bin can take something
	enum class ERecycleCheck
	{
		Fits,
		TooBig,
		// Its drive has none (a network drive, a USB stick), or it's turned off
		NoRecycleBin
	};

	// Whether the Recycle Bin can take a file, or a folder with everything in it. A folder is measured, so ask once
	// rather than every frame. The limit is Windows' own setting, which it doesn't document: Fits can be wrong, so
	// MoveToRecycleBin still asks.
	// Always Fits on Linux, where MoveToRecycleBin leaves what the Trash can't take.
	ERecycleCheck CheckRecycleBin(const Filepath& path);

	// What MoveToRecycleBin does on Windows with something the Recycle Bin can't take
	enum class EUnrecyclable
	{
		// Windows asks whether to delete something too big for it permanently. Where there's no Recycle Bin, it's left
		// where it is.
		Ask,
		// Left where it is without asking
		Keep,
		// Deletes it permanently without asking, for when the user has agreed to that
		Delete
	};

	// Moves a file, or a folder with everything in it, to the Recycle Bin. False if it couldn't, e.g. the path doesn't
	// exist, a file in it is open elsewhere or the user said no.
	bool MoveToRecycleBin(const Filepath& path, EUnrecyclable unrecyclable = EUnrecyclable::Ask);

	// What the desktop calls these, for the UI's text: "Explorer" and "Recycle Bin" on Windows
	const char* GetFileBrowserName();
	const char* GetRecycleBinName();
}
