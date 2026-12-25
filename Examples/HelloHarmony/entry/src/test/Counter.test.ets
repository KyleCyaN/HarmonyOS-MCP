import { describe, it, expect } from '@ohos/hypium';
import { Counter } from '../main/ets/model/Counter';

export default function counterTest() {
  describe('CounterSuite', () => {
    it('startsWithZero', 0, () => {
      expect(new Counter(3).value).assertEqual(0);
    });
    it('stopsAtTheLimit', 0, () => {
      const counter = new Counter(2);
      expect(counter.add()).assertTrue();
      expect(counter.add()).assertTrue();
      expect(counter.add()).assertFalse();
      expect(counter.value).assertEqual(2);
    });
    it('resets', 0, () => {
      const counter = new Counter(2);
      counter.add();
      counter.reset();
      expect(counter.value).assertEqual(0);
    });
  });
}
