#pragma once

#include "Project.hpp"

#include <vke/Renderer3D.hpp>

// Hands a project's shaders and post-process to the renderer. One that cannot
// be loaded is reported and left out: its materials are drawn with "basic", or
// keep the version that was registered before.
template <class Report>
void registerShaders(vke::Renderer3D& renderer, const Project& project, Report report) {
    for (const auto& s : project.shaders) {
        if (s.name.empty()) continue;
        try {
            if (s.skinned) renderer.registerSkinnedShader(s.name, s.vert, s.frag);
            else renderer.registerShader(s.name, s.vert, s.frag);
        } catch (const std::exception& ex) {
            report("Cannot register shader " + s.name + ": " + ex.what());
        }
    }
    if (!project.hasPostProcess) return;
    try {
        renderer.setPostProcessShader(project.postVert, project.postFrag);
        renderer.postProcessStrength = project.postStrength;
        renderer.postProcessParams = project.postParams;
    } catch (const std::exception& ex) {
        report(std::string("Post-process disabled: ") + ex.what());
    }
}
