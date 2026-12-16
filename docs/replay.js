// The Markdown transcript stays readable without JavaScript. This recording
// contains only plain output events in asciicast v2 format.
const link = document.querySelector('a[href="../match.cast"]');
const output = document.createElement('pre');
const button = document.createElement('button');
button.textContent = 'Play terminal session';
link.textContent = 'Download the recording';
link.parentElement.after(button, output);
output.hidden = true;
button.onclick = async () => {
  button.disabled = true;
  output.hidden = false;
  output.textContent = '';
  try {
    const response = await fetch(link.href);
    if (!response.ok) throw new Error();
    const lines = (await response.text()).trim().split('\n');
    let previous = 0;
    for (const line of lines.slice(1)) {
      const [time, type, text] = JSON.parse(line);
      if (type !== 'o') continue;
      await new Promise(resolve => setTimeout(resolve, (time - previous) * 1000));
      output.append(text.replaceAll('\r', ''));
      previous = time;
    }
  } catch {
    output.textContent = 'Playback unavailable. See the transcript below.';
  } finally {
    button.disabled = false;
  }
};
