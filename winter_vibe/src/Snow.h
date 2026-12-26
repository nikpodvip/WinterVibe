#pragma once

namespace Snow {

void Init();
void Update(float dt);
void Render();
void Shutdown();

bool  IsInInterior();
bool  IsCameraUnderCover();
float GetGlobalAlpha();

} // namespace Snow
