#pragma once
#include "framework.h"
#include "Settings.h"

inline FrameworkElement FindDescendantByName(DependencyObject const& root, hstring const& name,
	std::wstring_view alternateType = {})
{
	if (!root) return nullptr;
	const int count = VisualTreeHelper::GetChildrenCount(root);
	for (int i = 0; i < count; ++i)
	{
		auto child = VisualTreeHelper::GetChild(root, i);
		if (auto element = child.try_as<FrameworkElement>())
		{
			if (element.Name() == name ||
				(!alternateType.empty() && winrt::get_class_name(element) == alternateType))
				return element;
		}
		if (auto result = FindDescendantByName(child, name, alternateType))
			return result;
	}
	return nullptr;
}
