#pragma once
#include "../common/types.h"
#include <imgui.h>
#include <implot.h>
#include <GLFW/glfw3.h>

void RenderSessionPlots(TelemetrySession* session);

void RenderOSMMapContent();

void RenderMainWindow(GLFWwindow* window);

void InitUI(GLFWwindow* window);
void CleanupUI();