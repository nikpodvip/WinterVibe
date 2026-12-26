#pragma once

namespace Menu {

using SaveCallback = void (*)(bool ok);

void ApplyStyle();
void Render();
void Toggle();
void SetOpen(bool open);
bool IsOpen();
void SetSaveCallback(SaveCallback cb);

} // namespace Menu
