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

#include "IEngineApplication.hpp"
#include <Common/Random.hpp>

namespace BetterThanNothing
{
	class Platform;
	class JobSystem;
	class RenderingDevice;
	class ResourceManager;
	class Editor;
	class Renderer;
	class Scene;
	class SystemManager;
	class CommandLine;

	class Engine
	{
	public:
		explicit Engine(IEngineApplication* application, const CommandLine& cmdLine);
		~Engine();

		Engine(const Engine&) = delete;
		Engine& operator=(const Engine&) = delete;
		Engine(Engine&&) = delete;
		Engine& operator=(Engine&&) = delete;

		void Run() const;

		[[nodiscard]] const RandomContext& GetRandomContext() const noexcept { return m_randomContext; }
		[[nodiscard]] uint64_t			   GetMasterSeed() const noexcept { return m_randomContext.GetMasterSeed(); }

	private:
		std::unique_ptr<JobSystem>		 m_jobSystem;
		std::unique_ptr<Platform>		 m_platform;
		std::unique_ptr<RenderingDevice> m_renderingDevice;
		std::unique_ptr<ResourceManager> m_resourceManager;
		std::unique_ptr<Editor>			 m_editor;
		std::unique_ptr<Renderer>		 m_renderer;
		std::unique_ptr<Scene>			 m_defaultScene;
		std::unique_ptr<SystemManager>	 m_systemManager;

		IEngineApplication*				 m_application;
		const CommandLine&				 m_cmdLine;
		RandomContext					 m_randomContext{};
	};
};
