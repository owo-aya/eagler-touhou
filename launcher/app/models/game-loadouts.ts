import {multiplayerConfigForProduct, multiplayerProductIdForGame, type GameId, type MultiplayerLoadoutConfig} from '../../src/contracts/product-catalog.mts';

const th18Characters = ['multiplayer.loadout.th15_reimu', 'multiplayer.loadout.th15_marisa',
  'multiplayer.character.th075_2', 'multiplayer.loadout.th15_sanae'].map((labelKey, character) => ({character, shot: 0, labelKey}));

export function gameLoadouts(game: GameId): readonly Pick<MultiplayerLoadoutConfig, 'character' | 'shot' | 'labelKey' | 'selection'>[] {
  if (game === 'th18') return th18Characters;
  const product = multiplayerProductIdForGame(game);
  return product ? multiplayerConfigForProduct(product)?.loadouts ?? [] : [];
}
