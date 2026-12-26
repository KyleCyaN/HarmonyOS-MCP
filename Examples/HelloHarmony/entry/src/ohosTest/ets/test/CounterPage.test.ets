import { Want } from '@kit.AbilityKit';
import { abilityDelegatorRegistry, Component, Driver, ON } from '@kit.TestKit';
import { describe, it, expect } from '@ohos/hypium';

const BUNDLE_NAME = 'com.example.helloharmony';

async function waitForControl(driver: Driver, id: string): Promise<Component> {
  const component = await driver.waitForComponent(ON.id(id).inWindow(BUNDLE_NAME), 10000);
  if (!component) {
    throw new Error(`Control "${id}" was not found in ${BUNDLE_NAME}. Check for a first-launch dialog and retry.`);
  }
  return component;
}

async function expectCount(driver: Driver, count: number): Promise<void> {
  const resources = abilityDelegatorRegistry.getAbilityDelegator().getAppContext().resourceManager;
  const expected = resources.getStringByNameSync('count', count);
  const selector = ON.id('count').text(expected).inWindow(BUNDLE_NAME);
  const component = await driver.waitForComponent(selector, 5000);
  if (!component) {
    const current = await waitForControl(driver, 'count');
    throw new Error(`Expected "${expected}", found "${await current.getText()}" in ${BUNDLE_NAME}.`);
  }
  expect(await component.getText()).assertEqual(expected);
}

async function click(driver: Driver, id: string): Promise<void> {
  const component = await waitForControl(driver, id);
  await component.click();
}

export default function counterPageTest() {
  describe('CounterPageSuite', () => {
    it('addAndReset', 0, async () => {
      const want: Want = { bundleName: BUNDLE_NAME, abilityName: 'EntryAbility' };
      await abilityDelegatorRegistry.getAbilityDelegator().startAbility(want);
      const driver = Driver.create();
      await waitForControl(driver, 'count');
      await driver.waitForIdle(300, 3000);
      await click(driver, 'reset');
      await expectCount(driver, 0);
      await click(driver, 'add');
      await expectCount(driver, 1);
      await click(driver, 'reset');
      await expectCount(driver, 0);
    });
  });
}
