// Runs before the first paint, so a stored theme does not flash.
try {
  const theme = localStorage.getItem('bf.theme');
  if (theme === 'light' || theme === 'dark') document.documentElement.dataset.theme = theme;
} catch {
  // Storage can be blocked; the system theme applies.
}
