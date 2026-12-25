var TRAIN = false;
var NL = String.fromCharCode(10);
function Node23(tag, pendingProps, key, mode) {
  this.tag = tag;
  this.key = key;
  this.elementType = null;
  this.type = null;
  this.stateNode = null;
  this.return = null;
  this.child = null;
  this.sibling = null;
  this.index = null;
  this.ref = null;
  this.refCleanup = null;
  this.pendingProps = pendingProps;
  this.memoizedProps = null;
  this.updateQueue = null;
  this.memoizedState = null;
  this.dependencies = null;
  this.mode = mode;
  this.flags = null;
  this.subtreeFlags = null;
  this.deletions = null;
  this.lanes = null;
  this.childLanes = null;
  this.alternate = null;
}
function make(tag, pendingProps, key, mode) { return new Node23(tag, pendingProps, key, mode); }
function build(depth, fanout) {
  var root = make(0, null, null, 3), level = [root], next, i, j, p, c, seq = 0, count = 1;
  for (i = 0; i < depth; i++) {
    next = [];
    for (j = 0; j < level.length; j++) {
      p = level[j];
      var prev = null;
      for (var k = 0; k < fanout; k++) {
        seq++;
        c = make((seq * 7) % 5, null, "k" + k, 3);
        c.return = p; c.index = k;
        c.pendingProps = { id: seq }; c.memoizedProps = c.pendingProps;
        if (prev === null) p.child = c; else prev.sibling = c;
        prev = c; next.push(c); count++;
      }
    }
    level = next;
  }
  root.extra = count;
  return root;
}
function run(n) { var h = 0, i, r; for (i = 0; i < n; i++) { r = build(4, 4); h = (h + r.extra + r.child.sibling.index) | 0; } return h; }
var out = ['train ' + run(40)];
if (!TRAIN) { out.push(run(400)); var r = build(2, 3); out.push(JSON.stringify([r.extra, Object.keys(r).length, r.child.sibling.return === r])); }
var text = out.join(NL), hsh = 0, i;
for (i = 0; i < text.length; i++) hsh = (hsh * 31 + text.charCodeAt(i)) | 0;
globalThis.result = hsh;
print(text);
