#ifndef SILLUNE_WIDGET_COLOR_PICKER_H
#define SILLUNE_WIDGET_COLOR_PICKER_H

#include <Windows.h>

struct SilluneWidgetColor
{
	BYTE red;
	BYTE green;
	BYTE blue;
	BYTE alpha;
};

class SilluneWidgetColorPicker
{
public:
	// The first swatch shows defaultColor, normally the setting's default.
	static bool Show(HWND owner, SilluneWidgetColor& color, COLORREF defaultColor = RGB(44, 44, 46));
};

#endif
