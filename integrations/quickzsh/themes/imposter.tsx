/** @jsxImportSource quickzsh */
// based on impasto by andreumassanet, GPL-3.0, see imposter/LICENSE
// this file is yours and the settings are in ~/.config/quickzsh/imposter.json
import { Box, Row } from "quickzsh";
import { Imposter } from "../imposter/index";

export const name = "Imposter";
export const summary = "Dynamic island & widgets";
export const preview = (
  <Row gap={4} align="center" justify="center">
    <Box width={26} height={8} radius={4} background="#000000" />
    <Box width={40} height={10} radius={5} background="#000000" />
    <Box width={26} height={8} radius={4} background="#000000" />
  </Row>
);

export default Imposter;
