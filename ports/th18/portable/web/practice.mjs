const labels = {
  'zh-CN': {
    title: '练习设置', stage: '关卡', section: '起点', character: '机体', difficulty: '难度',
    resources: '初始资源', life: '残机', lifeFragments: '残机碎片', bomb: '符卡',
    bombFragments: '符卡碎片', power: '火力', funds: '资金', score: '分数',
    phase: '阶段', dialogue: '播放对话', start: '开始练习', cancel: '取消',
    stageStart: '关卡开头', chapter: '关段', extra: '额外关卡',
    difficulties: ['简单', '普通', '困难', '疯狂', '额外'],
    characters: ['博丽灵梦', '雾雨魔理沙', '十六夜咲夜', '东风谷早苗'],
    rejected: '游戏暂时无法进入练习。请返回标题画面后再试。',
  },
  'en-US': {
    title: 'Practice setup', stage: 'Stage', section: 'Start point', character: 'Character',
    difficulty: 'Difficulty', resources: 'Starting resources', life: 'Lives',
    lifeFragments: 'Life pieces', bomb: 'Bombs', bombFragments: 'Bomb pieces',
    power: 'Power', funds: 'Funds', score: 'Score', phase: 'Phase', dialogue: 'Play dialogue',
    start: 'Start practice', cancel: 'Cancel', stageStart: 'Stage opening', chapter: 'Chapter',
    extra: 'Extra stage', difficulties: ['Easy', 'Normal', 'Hard', 'Lunatic', 'Extra'],
    characters: ['Reimu Hakurei', 'Marisa Kirisame', 'Sakuya Izayoi', 'Sanae Kochiya'],
    rejected: 'Practice is unavailable here. Return to the title screen and try again.',
  },
  'ja-JP': {
    title: '練習設定', stage: 'ステージ', section: '開始地点', character: '自機',
    difficulty: '難易度', resources: '初期リソース', life: '残機', lifeFragments: '残機の欠片',
    bomb: 'ボム', bombFragments: 'ボムの欠片', power: 'パワー', funds: '資金', score: 'スコア',
    phase: 'フェーズ', dialogue: '会話を表示', start: '練習開始', cancel: 'キャンセル',
    stageStart: 'ステージ冒頭', chapter: '区間', extra: 'エクストラステージ',
    difficulties: ['Easy', 'Normal', 'Hard', 'Lunatic', 'Extra'],
    characters: ['博麗霊夢', '霧雨魔理沙', '十六夜咲夜', '東風谷早苗'],
    rejected: 'ここでは練習を開始できません。タイトル画面に戻ってください。',
  },
};

const resourceFields = [
  ['life', 0, 7, 7], ['lifeFragments', 0, 2, 0],
  ['bomb', 0, 7, 7], ['bombFragments', 0, 2, 0],
  ['power', 100, 400, 400], ['funds', 0, 999990, 0], ['score', 0, 42949672950, 0, 10],
];

export function createPracticePanel({canvas, state, clearInput}) {
  const tools = document.querySelector('#practice-tools');
  const toggle = document.querySelector('#practice-toggle');
  const dialog = document.querySelector('#practice-dialog');
  const form = document.querySelector('#practice-form');
  const selection = document.querySelector('#practice-selection');
  const resources = document.querySelector('#practice-resource-fields');
  const error = document.querySelector('#practice-status');
  const current = document.querySelector('#practice-current');
  const fields = {};
  let runtime, catalog, locale, copy;
  let enabled = false, mobile = false, mobileVisible = false, available = false;
  let nextRefresh = 0;

  function addField(container, name, control) {
    const label = document.createElement('label');
    label.dataset.field = name;
    if (control.type === 'checkbox') label.append(control, copy[name]);
    else label.append(copy[name], control);
    control.name = name;
    fields[name] = control;
    container.append(label);
  }

  function addNumber(container, name, min, max, value, step = 1) {
    const input = document.createElement('input');
    Object.assign(input, {type: 'number', min, max, step, value, required: true, inputMode: 'numeric'});
    addField(container, name, input);
  }

  function setOptions(control, entries, selected) {
    control.replaceChildren(...entries.map(([id, label]) => new Option(label, id)));
    if (entries.some(([id]) => id === selected)) control.value = selected;
  }

  function stageLabel(stage) {
    return stage === 7 ? copy.extra : `${copy.stage} ${stage}`;
  }

  function sectionLabel(section, difficulty) {
    return section.names[difficulty][Object.keys(labels).indexOf(locale)];
  }

  function sectionOptions(stage, difficulty) {
    const entries = [[0, copy.stageStart]];
    for (let chapter = 1; chapter <= catalog.chapters[stage - 1]; chapter++) {
      entries.push([10000 + stage * 100 + chapter, `${copy.chapter} ${chapter}`]);
    }
    for (const section of catalog.sections) {
      if (section.stage === stage && section.names[difficulty])
        entries.push([section.id, sectionLabel(section, difficulty)]);
    }
    return entries;
  }

  function syncSection() {
    const section = catalog.sections.find(entry => entry.id === Number(fields.section.value));
    const maxPhase = section?.maxPhase ?? 0;
    fields.phase.max = maxPhase;
    fields.phase.value = Math.min(maxPhase, fields.phase.valueAsNumber);
    fields.phase.disabled = fields.phase.parentElement.hidden = !maxPhase;
    fields.dialogue.disabled = fields.dialogue.parentElement.hidden = !section?.dialogue;
    if (fields.dialogue.disabled) fields.dialogue.checked = false;
  }

  function syncRoute() {
    const stage = Number(fields.stage.value);
    const difficulty = Number(fields.difficulty.value || 1);
    const levels = stage === 7 ? [4] : [0, 1, 2, 3];
    const selected = stage === 7 ? 4 : difficulty === 4 ? 1 : difficulty;
    setOptions(fields.difficulty, levels.map(id => [id, copy.difficulties[id]]), selected);
    setOptions(fields.section, sectionOptions(stage, Number(fields.difficulty.value)), Number(fields.section.value));
    syncSection();
  }

  function publishOpen() {
    document.documentElement.dataset.browserPracticeOpen = String(dialog.open);
    window.dispatchEvent(new CustomEvent('eagler-thprac-menu', {detail: {
      open: dialog.open, practice: dialog.open, mobile: dialog.open && mobileVisible,
    }}));
  }

  function close() {
    if (!dialog.open) return;
    dialog.close();
    mobileVisible = false;
    publishOpen();
    canvas.focus({preventScroll: true});
  }

  function open() {
    if (dialog.open || !available) return;
    clearInput();
    error.hidden = true;
    dialog.showModal();
    publishOpen();
  }

  function handleKey(code, down, repeat = false) {
    if (dialog.open && code === 'Escape') {
      if (down && !repeat) close();
      return true;
    }
    if (code !== 'F12' && code !== 'Backspace') return false;
    if (dialog.open && code === 'Backspace') return false;
    if (!dialog.open && !available) return false;
    if (down && !repeat) {
      if (dialog.open) close();
      else open();
    }
    return true;
  }

  toggle.addEventListener('click', open);
  document.querySelector('#practice-cancel').addEventListener('click', close);
  dialog.addEventListener('cancel', event => { event.preventDefault(); close(); });
  for (const type of ['keydown', 'keyup']) {
    dialog.addEventListener(type, event => event.stopPropagation());
  }
  form.addEventListener('submit', event => {
    event.preventDefault();
    const started = runtime._th18_practice_start(
      Number(fields.stage.value), Number(fields.section.value), Number(fields.character.value),
      Number(fields.difficulty.value), fields.life.valueAsNumber, fields.lifeFragments.valueAsNumber,
      fields.bomb.valueAsNumber, fields.bombFragments.valueAsNumber, fields.power.valueAsNumber,
      fields.funds.valueAsNumber, fields.score.valueAsNumber / 10, Number(fields.phase.value),
      Number(fields.dialogue.checked),
    );
    if (started) {
      available = false;
      tools.hidden = true;
      close();
    } else {
      error.hidden = false;
      error.textContent = copy.rejected;
    }
  });

  return {
    get open() { return dialog.open; },
    handleKey,
    async configure(module, options) {
      runtime = module;
      const useThprac = !!options.thpracEnabled && typeof runtime._th18_practice_start === 'function';
      runtime._th18_practice_enabled?.(Number(useThprac));
      enabled = useThprac && !options.replayViewer;
      if (!enabled) return;
      locale = Object.hasOwn(labels, options.thpracLocale) ? options.thpracLocale : 'en-US';
      copy = labels[locale];
      const response = await fetch(new URL('./practice-catalog.json', import.meta.url));
      catalog = await response.json();
      dialog.lang = locale;
      tools.lang = locale;
      toggle.textContent = copy.title;
      document.querySelector('#practice-heading').textContent = copy.title;
      document.querySelector('#practice-start').textContent = copy.start;
      document.querySelector('#practice-cancel').textContent = copy.cancel;
      document.querySelector('#practice-resources').textContent = copy.resources;
      selection.replaceChildren();
      resources.replaceChildren();
      for (const name of ['stage', 'character', 'difficulty', 'section'])
        addField(selection, name, document.createElement('select'));
      addNumber(selection, 'phase', 0, 0, 0);
      const dialogue = document.createElement('input');
      dialogue.type = 'checkbox';
      addField(selection, 'dialogue', dialogue);
      for (const args of resourceFields) addNumber(resources, ...args);
      setOptions(fields.stage, catalog.chapters.map((_, i) => [i + 1, stageLabel(i + 1)]), 1);
      setOptions(fields.character, copy.characters.map((name, i) => [i, name]), 0);
      syncRoute();
      fields.stage.addEventListener('change', syncRoute);
      fields.difficulty.addEventListener('change', syncRoute);
      fields.section.addEventListener('change', syncSection);
    },
    touchControls(message) {
      if (!enabled) return;
      if (typeof message.thpracMobilePanelsEnabled === 'boolean') mobile = message.thpracMobilePanelsEnabled;
      if (typeof message.thpracMobilePanelsVisible !== 'boolean') return;
      const visible = mobile && message.thpracMobilePanelsVisible;
      if (visible === mobileVisible) return;
      mobileVisible = visible;
      if (visible && available) open();
      else if (visible) {
        mobileVisible = false;
        publishOpen();
      }
      else close();
    },
    presented() {
      if (!enabled || performance.now() < nextRefresh) return;
      nextRefresh = performance.now() + 150;
      const snapshot = state();
      available = snapshot?.app === 4 && snapshot.sub === 2 && (snapshot.menu === 1 || snapshot.menu === 8);
      if (!available && dialog.open) close();
      toggle.hidden = !available;
      const stage = snapshot?.stage === snapshot?.practiceStage ? snapshot?.stage : 0;
      const section = snapshot?.practiceSection;
      const match = !stage || section == null ? '' : sectionOptions(stage, snapshot.difficulty)
        .find(([id]) => id === section)?.[1];
      const title = stage ? [stageLabel(stage), match].filter(Boolean).join(' · ') : '';
      if (current.textContent !== title) current.textContent = title;
      tools.hidden = !available && !stage;
    },
    stopped() {
      close();
      available = false;
      mobileVisible = false;
      tools.hidden = true;
      current.textContent = '';
    },
  };
}
