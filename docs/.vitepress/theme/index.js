import { h } from 'vue';
import DefaultTheme from 'vitepress/theme';
import './custom.css';

import SiteFooter from './components/SiteFooter.vue';
import DiagramFrame from './components/DiagramFrame.vue';
import ExecutionPipelineDiagram from './components/ExecutionPipelineDiagram.vue';
import GcArchitectureDiagram from './components/GcArchitectureDiagram.vue';
import WasmGuardDiagram from './components/WasmGuardDiagram.vue';
import OffThreadCompileDiagram from './components/OffThreadCompileDiagram.vue';
import DeepEmbeddingDiagram from './components/DeepEmbeddingDiagram.vue';
import CdpLateAttachDiagram from './components/CdpLateAttachDiagram.vue';

export default {
  extends: DefaultTheme,
  Layout: () => h(DefaultTheme.Layout, null, {
    'doc-after': () => h(SiteFooter, { inDoc: true }),
    'layout-bottom': () => h(SiteFooter),
  }),
  enhanceApp({ app }) {
    app.component('DiagramFrame', DiagramFrame);
    app.component('ExecutionPipelineDiagram', ExecutionPipelineDiagram);
    app.component('GcArchitectureDiagram', GcArchitectureDiagram);
    app.component('WasmGuardDiagram', WasmGuardDiagram);
    app.component('OffThreadCompileDiagram', OffThreadCompileDiagram);
    app.component('DeepEmbeddingDiagram', DeepEmbeddingDiagram);
    app.component('CdpLateAttachDiagram', CdpLateAttachDiagram);
  },
};
