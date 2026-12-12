// Map the compiler's byte columns to textarea offsets. Some graph errors
// point at the declaration or endpoint rather than the offending name.
function locate(d, files) {
  const file = Object.keys(files).find(f => d.file === f || d.file.endsWith('/' + f));
  const rows = file ? files[file].split('\n') : [];
  const text = rows[d.line - 1];
  const suggestion = d.message.match(/\(did you mean '(\w+)'\?\)/);
  const message = d.message.replace(/ \(did you mean '\w+'\?\)/, '')
    .replace(" (run 'ratsnest describe' for the list)", '');
  const result = {...d, message, file: file || d.file, text};
  if (text === undefined) return result;
  let col = 0, bytes = 1;
  for (const ch of text) {
    if (bytes >= d.col) break;
    bytes += new TextEncoder().encode(ch).length;
    col += ch.length;
  }
  const tail = text.slice(col);
  const type = /unknown module type/.test(message);
  const port = /has no (input|output) '/.test(message);
  const value = /expects (one of|a finite)/.test(message);
  const prefix = type ? tail.match(/^[\w.]+\s*=\s*/) :
    port ? tail.match(/^(?:\w+\.)+/) :
    value ? tail.match(/^\w+\s*:\s*/) : null;
  col += prefix?.[0].length || 0;
  const token = text.slice(col).match(/^\w+|^./u)?.[0] || '';
  const start = rows.slice(0,d.line-1).reduce((n,s) => n+s.length+1, 0) + col;
  const quoted = [...message.matchAll(/'(\w+)'/g)].map(m => m[1]);
  // Only offer a replacement when a compiler suggestion matches this span.
  if (suggestion && token && (quoted.includes(token) || (value && prefix))) {
    result.fix = suggestion[1];
  }
  if (/expected ':' after parameter/.test(message)) result.help = 'Separate the name and value with a colon, e.g. freq: 220hz.';
  else if (/expected ',' between/.test(message)) result.help = 'Add a comma before the next parameter or close the block with }.';
  else if (/unknown module type/.test(message)) result.help = 'Use a module type such as vco, vca or stepseq after =.';
  else if (/unknown module '/.test(message)) result.help = 'Check the instance name on the left side of its declaration.';
  else if (/expected a module declaration/.test(message)) result.help = 'Try a declaration like tone = vco {} or a cable like tone -> out.in.';
  return {...result, start, col:col+1, token};
}
if (typeof module !== 'undefined') module.exports = locate;
