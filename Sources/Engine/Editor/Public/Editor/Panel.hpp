/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 *	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 *	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <string>

namespace BetterThanNothing
{
	class Editor;
	class Scene;

	class Panel
	{
	public:
		explicit Panel(const std::string_view name) : m_name(name) {}
		virtual ~Panel() = default;

		virtual void OnRender(Scene* scene) = 0;

		// Returns true for the ViewportPanel. Used by Editor for viewport
		// maximization logic instead of fragile string comparison.
		[[nodiscard]] virtual bool IsViewportPanel() const { return false; }

		void							 SetEditor(Editor* editor) { m_ownerEditor = editor; }
		void							 SetOpen(const bool isOpen) { m_isOpen = isOpen; }
		[[nodiscard]] bool				 IsOpen() const { return m_isOpen; }
		[[nodiscard]] bool*				 GetOpenPtr() { return &m_isOpen; }
		[[nodiscard]] const std::string& GetName() const { return m_name; }

	protected:
		Editor* m_ownerEditor = nullptr;

	private:
		std::string m_name;
		bool		m_isOpen = true;
	};
}
