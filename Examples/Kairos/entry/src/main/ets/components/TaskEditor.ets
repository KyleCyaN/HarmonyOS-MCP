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
      .padding({ left: 16, right: 16 })
      .borderRadius(16)
      .textAlign(TextAlign.Center)
      .backgroundColor(selected ? $r('app.color.brand') : $r('app.color.bg_soft'))
      .fontColor(selected ? $r('app.color.on_brand') : $r('app.color.text_primary'))
      .id(chipId)
      .onClick(onPick)
  }

  build() {
    Column({ space: 16 }) {
      Text(this.task ? '编辑任务' : '新建任务')
        .fontSize(20)
        .fontWeight(FontWeight.Bold)
        .fontColor($r('app.color.text_primary'))

      TextInput({ text: this.name, placeholder: '任务标题' })
        .id('editor_title')
        .height(44)
        .maxLength(40)
        .onChange((value: string) => {
          this.name = value;
        })

      TextArea({ text: this.note, placeholder: '备注（可选）' })
        .id('editor_note')
        .height(88)
        .maxLength(120)
        .onChange((value: string) => {
          this.note = value;
        })

      Text('优先级')
        .fontSize(13)
        .fontColor($r('app.color.text_secondary'))

      Row({ space: 8 }) {
        ForEach(PRIORITY_NAMES, (label: string, index: number) => {
          this.chip(label, `editor_priority_${index}`, this.priority === index, () => this.pickPriority(index));
        }, (label: string, index: number) => `${label}-${this.priority === index}`)
      }

      Text('标签')
        .fontSize(13)
        .fontColor($r('app.color.text_secondary'))

      Row({ space: 8 }) {
        ForEach(TAG_NAMES, (value: string, index: number) => {
          this.chip(value, `editor_tag_${index}`, this.tag === value, () => this.pickTag(value));
        }, (value: string) => `${value}-${this.tag === value}`)
      }

      Row({ space: 12 }) {
        Button('取消')
          .id('editor_cancel')
          .backgroundColor($r('app.color.bg_soft'))
          .fontColor($r('app.color.text_primary'))
          .onClick(() => this.onClose())
        Button('保存')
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
