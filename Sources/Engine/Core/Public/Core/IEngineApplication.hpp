/*
 *	Better than Nothing
 *	Copyright (C) 2026 kakesinfo
 *
 *	This program is free software: you can redistribute it and/or modify
 *	it under the terms of the GNU General Public License as published by
 * 	the Free Software Foundation, either version 3 of the License, or
 *	(at your option) any later version.
 *
 *	This program is distributed in the hope that it will be useful,
 *	but WITHOUT ANY WARRANTY; without even the implied warranty of
 *	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *	GNU General Public License for more details.
 *
 *	You should have received a copy of the GNU General Public License
 * 	along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <Common/Random.hpp>
#include <memory>

namespace BetterThanNothing
{
	class UpdateContext;
	class Scene;
	class CommandLine;

	class IEngineApplication
	{
	public:
		virtual ~IEngineApplication() = default;

		virtual void OnEnable(Scene* scene) = 0;
		virtual void OnUpdate(Scene* scene, float deltaTime) = 0;
		virtual void OnDisable() = 0;

		// Called by the Engine before OnEnable, gives the application access to command-line arguments.
		virtual void SetCommandLine(const CommandLine* cmdLine) { m_cmdLine = cmdLine; }

		// Default master RNG seed for this application (overridable via --seed).
		[[nodiscard]] virtual uint64_t GetDefaultMasterSeed() const { return kDefaultMasterSeed; }

		// Called by the Engine before OnEnable with the resolved master seed context.
		virtual void SetRandomContext(const RandomContext& randomContext) { m_randomContext = randomContext; }

		[[nodiscard]] const RandomContext& GetRandomContext() const noexcept { return m_randomContext; }
		[[nodiscard]] uint64_t			   GetMasterSeed() const noexcept { return m_randomContext.GetMasterSeed(); }

	protected:
		const CommandLine* m_cmdLine = nullptr;
		RandomContext	   m_randomContext{};
	};

	extern std::unique_ptr<IEngineApplication> CreateEngineApplication();
}
