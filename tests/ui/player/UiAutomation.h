#ifndef BML_UI_AUTOMATION_H
#define BML_UI_AUTOMATION_H

class ModContext;

namespace UiAutomation {

void Start(ModContext &runtime);
void OnStartLevel();
void OnBallNavActive();
void AdvanceFrame();
void Shutdown();

} // namespace UiAutomation

#endif // BML_UI_AUTOMATION_H
