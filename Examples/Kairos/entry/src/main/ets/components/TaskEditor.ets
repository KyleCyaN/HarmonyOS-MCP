import { LengthMetrics } from '@kit.ArkUI';
import { AppStore } from '../model/AppStore';
import { Priority, PRIORITY_NAMES, TAG_NAMES, TaskItem } from '../model/Models';

@ComponentV2
export struct TaskEditor {
  @Param task: TaskItem | undefined = undefined;
  @Event onClose: () => void = () => {};
  @Local store: AppStore = AppStore.instance;
  @Local name: string = '';
  @Local note: string = '';
  @Local tag: string = TAG_NAMES[0];
  @Local priority: Priority = Priority.Medium;

  aboutToAppear(): void {
    if (this.task !== undefined) {
      this.name = this.task.title;
      this.note = this.task.note;
      this.tag = this.task.tag;
      this.priority = this.task.priority;
    }
  }

  private pickPriority(index: number): void {
    this.priority = index as Priority;
  }

  private pickTag(value: string): void {
    this.tag = value;
  }

  private save(): void {
    if (this.task !== undefined) {
      this.store.updateTask(this.task.id, this.name, this.note, this.tag, this.priority);
    } else {
      this.store.addTask(this.name, this.note, this.tag, this.priority);
    }
    this.onClose();
  }

  @Builder
  chip(label: string, chipId: string, selected: boolean, onPick: () => void) {
    Text(label)
      .fontSize(13)
      .height(32)
      .padding({ start: LengthMetrics.vp(12), end: LengthMetrics.vp(12) })
      .borderRadius(16)
      .textAlign(TextAlign.Center)
      .backgroundColor(selected ? $r('app.color.brand') : $r('app.color.bg_soft'))
      .fontColor(selected ? $r('app.color.on_brand') : $r('app.color.text_primary'))
      .id(chipId)
      .onClick(onPick)
  }

  build() {
    Column({ space: 16 }) {
      Text(this.task ? $r('app.string.core_task_edit') : $r('app.string.core_task_new'))
        .fontSize(20)
        .fontWeight(FontWeight.Bold)
        .fontColor($r('app.color.text_primary'))

      TextInput({ text: this.name, placeholder: $r('app.string.core_title_hint') })
        .id('editor_title')
        .height(44)
        .maxLength(40)
        .onChange((value: string) => {
          this.name = value;
        })

      TextArea({ text: this.note, placeholder: $r('app.string.core_note_hint') })
        .id('editor_note')
        .height(88)
        .maxLength(120)
        .onChange((value: string) => {
          this.note = value;
        })

      Text($r('app.string.core_priority'))
        .fontSize(13)
        .fontColor($r('app.color.text_secondary'))

      Row({ space: 8 }) {
        ForEach(PRIORITY_NAMES, (_label: string, index: number) => {
          this.chip(this.store.priorityName(index), `editor_priority_${index}`, this.priority === index,
            () => this.pickPriority(index));
        }, (label: string, index: number) => `${label}-${this.priority === index}`)
      }

      Text($r('app.string.core_tag'))
        .fontSize(13)
        .fontColor($r('app.color.text_secondary'))

      Row({ space: 8 }) {
        ForEach(TAG_NAMES, (value: string, index: number) => {
          this.chip(this.store.tagName(value), `editor_tag_${index}`, this.tag === value, () => this.pickTag(value));
        }, (value: string) => `${value}-${this.tag === value}`)
      }

      Row({ space: 12 }) {
        Button($r('app.string.core_cancel'))
          .id('editor_cancel')
          .backgroundColor($r('app.color.bg_soft'))
          .fontColor($r('app.color.text_primary'))
          .onClick(() => this.onClose())
        Button($r('app.string.core_save'))
          .id('editor_save')
          .backgroundColor($r('app.color.brand'))
          .fontColor($r('app.color.on_brand'))
          .enabled(this.name.trim().length > 0)
          .onClick(() => this.save())
      }
      .width('100%')
      .justifyContent(FlexAlign.End)
    }
    .alignItems(HorizontalAlign.Start)
    .width('100%')
    .padding(24)
  }
}
