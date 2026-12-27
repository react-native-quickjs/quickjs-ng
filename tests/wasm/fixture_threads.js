// One worker of threads.js: it makes an instance over the memory it is sent, and calls what it is told to.
import * as os from "qjs:os";
const port = os.Worker.parent;
let e, memory;
port.onmessage = ({ data }) => {
  if (data.end) return void (port.onmessage = null);
  if (data.program) {
    memory = data.memory;
    e = new WebAssembly.Instance(data.program instanceof WebAssembly.Module ? data.program : new WebAssembly.Module(data.program), { m: { memory } }).exports;
    const b = data.buffer;
    return port.postMessage({ ready: memory instanceof WebAssembly.Memory && b instanceof SharedArrayBuffer && Object.isFrozen(b) && b.byteLength === memory.buffer.byteLength });
  }
  let r, error;
  try {
    r = data.f === 'length' ? memory.buffer.byteLength : e[data.f](...data.args);
  } catch (x) {
    error = `${x.name}: ${x.message}`;
  }
  port.postMessage({ r, error });
};
