import { Want } from '@kit.AbilityKit';
import { abilityDelegatorRegistry, Driver, ON } from '@kit.TestKit';
import { describe, it, expect } from '@ohos/hypium';

async function textOf(driver: Driver, id: string): Promise<string> {
  const component = await driver.findComponent(ON.id(id));
  return component.getText();
}

async function click(driver: Driver, id: string): Promise<void> {
  const component = await driver.findComponent(ON.id(id));
  await component.click();
  await driver.waitForIdle(200, 3000);
}

export default function counterPageTest() {
  describe('CounterPageSuite', () => {
    it('addAndReset', 0, async () => {
      const want: Want = { bundleName: 'com.example.helloharmony', abilityName: 'EntryAbility' };
      await abilityDelegatorRegistry.getAbilityDelegator().startAbility(want);
      const driver = Driver.create();
      await driver.waitForComponent(ON.id('add'), 10000);
      const first = await textOf(driver, 'count');
      await click(driver, 'add');
      const second = await textOf(driver, 'count');
      expect(second === first).assertFalse();
      await click(driver, 'reset');
      expect(await textOf(driver, 'count')).assertEqual(first);
    });
  });
}
