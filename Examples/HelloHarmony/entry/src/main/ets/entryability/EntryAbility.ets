import { UIAbility } from '@kit.AbilityKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { window } from '@kit.ArkUI';

export default class EntryAbility extends UIAbility {
  onWindowStageCreate(windowStage: window.WindowStage): void {
    windowStage.loadContent('pages/Index', (error) => {
      if (error.code) {
        hilog.error(0x0000, 'HelloHarmony', 'The page could not be loaded: %{public}s', JSON.stringify(error));
        return;
      }
      hilog.info(0x0000, 'HelloHarmony', 'The page is ready');
    });
  }
}
